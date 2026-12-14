#include "TextureMode.h"

#include <d3d11.h>
#include <objbase.h>
#include <DirectXTex.h>

#include <array>
#include <fstream>
#include <condition_variable>
#include <list>
#include <thread>

namespace FMST::Tex
{
	namespace
	{
		constexpr int kSlots = 128;
		constexpr std::size_t kCacheMax = 8;  // decoded originals kept in RAM (a 4K texture is 64 MB)
		const DirectX::TEX_FILTER_FLAGS kFilter = DirectX::TEX_FILTER_LINEAR | DirectX::TEX_FILTER_FORCE_NON_WIC;

		using File = std::shared_ptr<const std::vector<std::uint8_t>>;

		// ---------------------------------------------------------------- slots (main thread)
		struct Slot
		{
			RE::NiPointer<RE::NiSourceTexture> tex;  // placeholder texture object we show through
			REX::W32::ID3D11Resource* placeholderRes{ nullptr };
			REX::W32::ID3D11ShaderResourceView* placeholderSrv{ nullptr };
			std::uint16_t placeholderW{ 4 };
			std::uint16_t placeholderH{ 4 };
			std::uint8_t placeholderMips{ 1 };
			ID3D11Resource* ourRes{ nullptr };
			ID3D11ShaderResourceView* ourSrv{ nullptr };

			bool used{ false };
			std::uint32_t generation{ 0 };
			// every material that shows this texture: parts with the same source texture and the same
			// settings share one slot (a body has many parts with the same few textures)
			struct User
			{
				RE::NiPointer<RE::BSLightingShaderProperty> owner;  // keeps the property alive while we work
				RE::BSShaderMaterial* ours{ nullptr };
			};
			std::vector<User> users;
			int field{ kDiffuse };  // which texture of the material it replaces
			bool ready{ false };     // the recoloured texture is on the GPU
			// what this slot makes
			std::string keyPath;
			Params keyParams;
			Match keyMatch;
			Seam keySeam;
		};
		std::array<Slot, kSlots> g_slots;
		int g_initState{ 0 };  // 0 not tried, 1 ready, -1 failed

		std::mutex g_errLock;
		std::string g_lastError;

		void SetError(std::string a_text)
		{
			logger::warn("{}", a_text);
			std::lock_guard lock(g_errLock);
			g_lastError = std::move(a_text);
		}

		// ---------------------------------------------------------------- worker
		struct Job
		{
			int slot{ -1 };
			std::uint32_t generation{ 0 };
			std::string path;
			File file;
			Params params;
			Match match;
			Seam seam;
			std::map<std::string, File> files;  // every other texture this job reads (body, tint, seam)
		};

		std::mutex g_jobLock;
		std::condition_variable_any g_jobCv;
		std::map<int, Job> g_jobs;  // one waiting job per slot: a newer one replaces an older one
		std::atomic<int> g_busy{ 0 };
		std::jthread* g_worker{ nullptr };  // never deleted: no join while the game shuts down

		// decoded originals, RGBA8, mip 0 (worker thread only)
		struct Decoded
		{
			std::string path;
			std::shared_ptr<DirectX::ScratchImage> image;
		};
		std::list<Decoded> g_cache;
		std::atomic<bool> g_clearCache{ false };

		// raw file bytes (main thread only), so slider moves do not read the files again
		std::map<std::string, File> g_files;

		std::shared_ptr<DirectX::ScratchImage> Decode(const std::string& a_path, const File& a_file)
		{
			for (auto it = g_cache.begin(); it != g_cache.end(); ++it) {
				if (it->path == a_path) {
					g_cache.splice(g_cache.begin(), g_cache, it);
					return it->image;
				}
			}
			if (!a_file) {
				return nullptr;
			}

			DirectX::TexMetadata meta{};
			DirectX::ScratchImage loaded;
			if (FAILED(DirectX::LoadFromDDSMemory(a_file->data(), a_file->size(), DirectX::DDS_FLAGS_NONE, &meta, loaded))) {
				SetError("Could not read " + a_path + " (not a DDS texture?)");
				return nullptr;
			}
			if (meta.dimension != DirectX::TEX_DIMENSION_TEXTURE2D || meta.arraySize != 1 || meta.IsCubemap()) {
				SetError("Skipped " + a_path + ": not a plain 2D texture");
				return nullptr;
			}

			const DXGI_FORMAT target = DirectX::IsSRGB(meta.format) ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB : DXGI_FORMAT_R8G8B8A8_UNORM;
			auto out = std::make_shared<DirectX::ScratchImage>();
			const DirectX::Image* src = loaded.GetImage(0, 0, 0);
			HRESULT hr = S_OK;
			if (DirectX::IsCompressed(meta.format)) {
				hr = DirectX::Decompress(*src, target, *out);
			} else if (meta.format != target) {
				hr = DirectX::Convert(*src, target, kFilter, DirectX::TEX_THRESHOLD_DEFAULT, *out);
			} else {
				hr = out->InitializeFromImage(*src);
			}
			if (FAILED(hr)) {
				SetError("Could not decode " + a_path);
				return nullptr;
			}

			g_cache.push_front({ a_path, out });
			while (g_cache.size() > kCacheMax) {
				g_cache.pop_back();
			}
			return out;
		}

		// ---------------------------------------------------------------- colour maths
		// Keeps the skin's detail (each pixel's colour relative to its brightness) and moves the
		// brightness itself, so dark skin stays detailed instead of turning into a flat colour.
		struct Curve
		{
			std::array<float, 256> luma{};
			float sat{ 1.0f };
			float col[3]{ 1, 1, 1 };
			float mix{ 1.0f };

			explicit Curve(const Params& a_p)
			{
				const float tone = std::clamp(a_p.tone, 0.0f, 3.0f);
				const float contrast = std::clamp(a_p.contrast, 0.2f, 4.0f);
				for (int i = 0; i < 256; ++i) {
					luma[i] = std::pow(i / 255.0f, contrast) * tone;
				}
				sat = std::clamp(a_p.saturation, 0.0f, 3.0f);
				for (int c = 0; c < 3; ++c) {
					col[c] = std::clamp(a_p.color[c], 0.0f, 8.0f);
				}
				mix = std::clamp(a_p.opacity, 0.0f, 1.0f);
			}

			void Apply(const std::uint8_t* a_in, float a_out[3]) const
			{
				const float r = a_in[0] / 255.0f;
				const float g = a_in[1] / 255.0f;
				const float b = a_in[2] / 255.0f;
				const float l = 0.2126f * r + 0.7152f * g + 0.0722f * b;
				const float nl = luma[std::min(255, static_cast<int>(l * 255.0f + 0.5f))];
				float cr = 1.0f, cg = 1.0f, cb = 1.0f;
				if (l > 0.0005f) {
					cr = 1.0f + (r / l - 1.0f) * sat;
					cg = 1.0f + (g / l - 1.0f) * sat;
					cb = 1.0f + (b / l - 1.0f) * sat;
				}
				a_out[0] = std::clamp(nl * cr * col[0], 0.0f, 1.0f);
				a_out[1] = std::clamp(nl * cg * col[1], 0.0f, 1.0f);
				a_out[2] = std::clamp(nl * cb * col[2], 0.0f, 1.0f);
				if (mix < 1.0f) {  // let the original texture show through
					a_out[0] = r + (a_out[0] - r) * mix;
					a_out[1] = g + (a_out[1] - g) * mix;
					a_out[2] = b + (a_out[2] - b) * mix;
				}
			}
		};

		// ---------------------------------------------------------------- smooth / sharp
		// box blur of the colour channels (alpha untouched); three rounds look like a soft gaussian
		void BoxH(const std::uint8_t* a_src, std::uint8_t* a_dst, std::size_t a_w, std::size_t a_h, std::size_t a_pitch, int a_r)
		{
			const int w = static_cast<int>(a_w);
			const int win = 2 * a_r + 1;
			for (std::size_t y = 0; y < a_h; ++y) {
				const std::uint8_t* s = a_src + y * a_pitch;
				std::uint8_t* d = a_dst + y * a_pitch;
				for (int c = 0; c < 3; ++c) {
					int sum = 0;
					for (int k = -a_r; k <= a_r; ++k) {
						sum += s[std::clamp(k, 0, w - 1) * 4 + c];
					}
					for (int x = 0; x < w; ++x) {
						d[x * 4 + c] = static_cast<std::uint8_t>((sum + win / 2) / win);
						sum += s[std::min(x + a_r + 1, w - 1) * 4 + c] - s[std::max(x - a_r, 0) * 4 + c];
					}
				}
				for (int x = 0; x < w; ++x) {
					d[x * 4 + 3] = s[x * 4 + 3];
				}
			}
		}

		void BoxV(const std::uint8_t* a_src, std::uint8_t* a_dst, std::size_t a_w, std::size_t a_h, std::size_t a_pitch, int a_r)
		{
			const int h = static_cast<int>(a_h);
			const int win = 2 * a_r + 1;
			const std::size_t n = a_w * 4;
			std::vector<int> sum(n, 0);
			auto row = [&](int a_y) { return a_src + static_cast<std::size_t>(std::clamp(a_y, 0, h - 1)) * a_pitch; };
			for (int k = -a_r; k <= a_r; ++k) {
				const auto* r = row(k);
				for (std::size_t i = 0; i < n; ++i) {
					sum[i] += r[i];
				}
			}
			for (int y = 0; y < h; ++y) {
				std::uint8_t* d = a_dst + static_cast<std::size_t>(y) * a_pitch;
				const std::uint8_t* self = row(y);
				for (std::size_t i = 0; i < n; ++i) {
					d[i] = (i & 3) == 3 ? self[i] : static_cast<std::uint8_t>((sum[i] + win / 2) / win);
				}
				const auto* add = row(y + a_r + 1);
				const auto* sub = row(y - a_r);
				for (std::size_t i = 0; i < n; ++i) {
					sum[i] += add[i] - sub[i];
				}
			}
		}

		// a_detail: -1 smooth .. 1 sharp. The radius grows with the texture size, so a 2K and a 4K
		// texture look the same in game.
		void Detail(DirectX::ScratchImage& a_img, float a_detail, float a_size)
		{
			const float amount = std::clamp(a_detail, -1.0f, 1.0f);
			if (std::fabs(amount) < 0.01f) {
				return;
			}
			const DirectX::Image* img = a_img.GetImage(0, 0, 0);
			const std::size_t w = img->width;
			const std::size_t h = img->height;
			if (w < 8 || h < 8) {
				return;
			}
			const float px = 1.5f * std::clamp(a_size, 0.25f, 4.0f) * static_cast<float>(std::max(w, h)) / 2048.0f;
			const int r = std::clamp(static_cast<int>(px + 0.5f), 1, 64);

			const std::size_t bytes = img->rowPitch * h;
			std::vector<std::uint8_t> a(bytes), b(bytes);
			BoxH(img->pixels, a.data(), w, h, img->rowPitch, r);
			BoxV(a.data(), b.data(), w, h, img->rowPitch, r);
			BoxH(b.data(), a.data(), w, h, img->rowPitch, r);
			BoxV(a.data(), b.data(), w, h, img->rowPitch, r);
			BoxH(b.data(), a.data(), w, h, img->rowPitch, r);
			BoxV(a.data(), b.data(), w, h, img->rowPitch, r);
			const std::uint8_t* blur = b.data();

			// smooth: towards the blur. Sharp: away from it (unsharp mask), at most 1.5x the detail.
			const float k = amount < 0.0f ? amount : amount * 1.5f;
			for (std::size_t y = 0; y < h; ++y) {
				std::uint8_t* p = img->pixels + y * img->rowPitch;
				const std::uint8_t* q = blur + y * img->rowPitch;
				for (std::size_t x = 0; x < w; ++x, p += 4, q += 4) {
					for (int c = 0; c < 3; ++c) {
						const float o = p[c];
						const float v = o + (o - q[c]) * k;
						p[c] = static_cast<std::uint8_t>(std::clamp(v, 0.0f, 255.0f) + 0.5f);
					}
				}
			}
		}

		void Recolour(const DirectX::Image& a_src, DirectX::ScratchImage& a_dst, const Params& a_p)
		{
			if (FAILED(a_dst.Initialize2D(a_src.format, a_src.width, a_src.height, 1, 1))) {
				throw std::runtime_error("out of memory");
			}
			const DirectX::Image* dst = a_dst.GetImage(0, 0, 0);
			const Curve curve(a_p);
			float px[3];
			for (std::size_t y = 0; y < a_src.height; ++y) {
				const std::uint8_t* in = a_src.pixels + y * a_src.rowPitch;
				std::uint8_t* out = dst->pixels + y * dst->rowPitch;
				for (std::size_t x = 0; x < a_src.width; ++x, in += 4, out += 4) {
					curve.Apply(in, px);
					out[0] = static_cast<std::uint8_t>(px[0] * 255.0f + 0.5f);
					out[1] = static_cast<std::uint8_t>(px[1] * 255.0f + 0.5f);
					out[2] = static_cast<std::uint8_t>(px[2] * 255.0f + 0.5f);
					out[3] = in[3];
				}
			}
		}

		// how the skin shader mixes a texture colour b with the tint colour t (vanilla Lighting.hlsl)
		float Skin(float a_b, float a_t)
		{
			return a_b * a_b + 2.0f * a_t * a_b * (1.0f - a_b);
		}

		const std::uint8_t* PixelAt(const DirectX::Image& a_img, float a_u, float a_v)
		{
			const auto x = std::min(a_img.width - 1, static_cast<std::size_t>(a_u * a_img.width));
			const auto y = std::min(a_img.height - 1, static_cast<std::size_t>(a_v * a_img.height));
			return a_img.pixels + y * a_img.rowPitch + x * 4;
		}

		constexpr int kGrid = 96;  // sample points per side when measuring average colours

		Params ResolveExact(const DirectX::Image& a_img, const Params& a_p, const char* a_what = "")
		{
			if (!a_p.exact) {
				return a_p;
			}
			Params p = a_p;
			p.exact = false;
			p.tone = 1.0f;
			p.opacity = 1.0f;  // measure the full recolour; opacity mixes afterwards
			for (int c = 0; c < 3; ++c) {
				p.color[c] = 1.0f;
			}
			// the texture's skin pixels after contrast / saturation (empty, black areas left out)
			std::vector<std::array<float, 3>> pts;
			pts.reserve(96 * 96);
			{
				const Curve curve(p);
				float px[3];
				for (int j = 0; j < 96; ++j) {
					for (int i = 0; i < 96; ++i) {
						const auto* in = PixelAt(a_img, (i + 0.5f) / 96.0f, (j + 0.5f) / 96.0f);
						if (in[0] + in[1] + in[2] < 15) {
							continue;
						}
						curve.Apply(in, px);
						pts.push_back({ px[0], px[1], px[2] });
					}
				}
			}
			if (pts.size() < 16) {
				return a_p;
			}
			const bool shader = a_p.shaderTint[0] >= 0.0f;
			float before[3]{};
			for (int c = 0; c < 3; ++c) {
				const float want = std::clamp(a_p.target[c], 0.0f, 1.0f);
				const float t = std::clamp(a_p.shaderTint[c], 0.0f, 2.0f);
				// what the channel looks like with multiplier k: the texture value, or the skin shader's mix of it
				auto mean = [&](float a_k) {
					double sum = 0;
					for (auto& q : pts) {
						const float b = std::min(1.0f, q[c] * a_k);
						sum += !shader ? b : a_p.hairShader ? b * t : Skin(b, t);
					}
					return static_cast<float>(sum / pts.size());
				};
				before[c] = mean(1.0f);
				// the result only grows with k: halve the range (k from 0.01 to 8)
				float lo = std::log(0.01f), hi = std::log(8.0f);
				for (int it = 0; it < 24; ++it) {
					const float mid = 0.5f * (lo + hi);
					(mean(std::exp(mid)) < want ? lo : hi) = mid;
				}
				p.color[c] = std::exp(0.5f * (lo + hi));
			}
			logger::info("Exact colour {}: looked {} -> x {:.2f} {:.2f} {:.2f} for #{} ({})", a_what,
				std::format("#{:02X}{:02X}{:02X}", int(before[0] * 255 + 0.5f), int(before[1] * 255 + 0.5f), int(before[2] * 255 + 0.5f)),
				p.color[0], p.color[1], p.color[2],
				std::format("{:02X}{:02X}{:02X}", int(a_p.target[0] * 255 + 0.5f), int(a_p.target[1] * 255 + 0.5f), int(a_p.target[2] * 255 + 0.5f)),
				!shader ? "texture" : a_p.hairShader ? "as the hair shader draws it" : "as the skin shader draws it");
			// fine-tune on top (the face's own tone and colour)
			const float tone = std::clamp(a_p.tone, 0.0f, 3.0f);
			for (int c = 0; c < 3; ++c) {
				p.color[c] = std::clamp(p.color[c] * tone * std::clamp(a_p.color[c], 0.0f, 8.0f), 0.0f, 8.0f);
			}
			p.opacity = a_p.opacity;
			return p;
		}


		// ---------------------------------------------------------------- dye (hair)
		// Every pixel gets the target colour, made lighter or darker by how its brightness compares with
		// the average of the opaque pixels. Very dark and even black hair textures (strands in the alpha)
		// get the colour this way; multiplying them can never reach it.
		void Dye(const DirectX::Image& a_src, DirectX::ScratchImage& a_dst, const Params& a_p, const std::string& a_what)
		{
			if (FAILED(a_dst.Initialize2D(a_src.format, a_src.width, a_src.height, 1, 1))) {
				throw std::runtime_error("out of memory");
			}
			auto lum = [](const std::uint8_t* a_px) {
				return (0.299f * a_px[0] + 0.587f * a_px[1] + 0.114f * a_px[2]) / 255.0f;
			};
			// average brightness of the opaque part (alpha >= half); all pixels if hardly any are opaque
			double sum = 0, sumAll = 0;
			std::size_t n = 0, nAll = 0;
			for (int j = 0; j < kGrid; ++j) {
				for (int i = 0; i < kGrid; ++i) {
					const auto* px = PixelAt(a_src, (i + 0.5f) / kGrid, (j + 0.5f) / kGrid);
					const float l = lum(px);
					sumAll += l;
					++nAll;
					if (px[3] >= 128) {
						sum += l;
						++n;
					}
				}
			}
			const float mean = static_cast<float>(n >= 16 ? sum / n : sumAll / std::max<std::size_t>(nAll, 1));
			constexpr float kLift = 0.02f;  // black textures: every pixel gets the target colour
			const float contrast = std::clamp(a_p.contrast, 0.2f, 4.0f);
			const float sat = std::clamp(a_p.saturation, 0.0f, 3.0f);
			const float opacity = std::clamp(a_p.opacity, 0.0f, 1.0f);
			float target[3];
			for (int c = 0; c < 3; ++c) {
				target[c] = std::clamp(a_p.target[c], 0.0f, 1.0f) * std::clamp(a_p.tone, 0.0f, 3.0f) * std::clamp(a_p.color[c], 0.0f, 8.0f);
			}
			logger::info("Dye {}: average brightness {:.3f} ({} opaque samples) -> #{:02X}{:02X}{:02X}", a_what, mean, n,
				int(std::min(1.0f, target[0]) * 255 + 0.5f), int(std::min(1.0f, target[1]) * 255 + 0.5f), int(std::min(1.0f, target[2]) * 255 + 0.5f));

			const DirectX::Image* dst = a_dst.GetImage(0, 0, 0);
			for (std::size_t y = 0; y < a_src.height; ++y) {
				const std::uint8_t* in = a_src.pixels + y * a_src.rowPitch;
				std::uint8_t* out = dst->pixels + y * dst->rowPitch;
				for (std::size_t x = 0; x < a_src.width; ++x, in += 4, out += 4) {
					const float r = std::pow((lum(in) + kLift) / (mean + kLift), contrast);
					float px[3];
					for (int c = 0; c < 3; ++c) {
						px[c] = target[c] * r;
					}
					const float grey = 0.299f * px[0] + 0.587f * px[1] + 0.114f * px[2];
					for (int c = 0; c < 3; ++c) {
						const float v = grey + (px[c] - grey) * sat;
						const float mixed = in[c] / 255.0f + (v - in[c] / 255.0f) * opacity;
						out[c] = static_cast<std::uint8_t>(std::clamp(mixed, 0.0f, 1.0f) * 255.0f + 0.5f);
					}
					out[3] = in[3];
				}
			}
		}

		// ---------------------------------------------------------------- neck seam
		// weight 1 at the seam, 0 from `width` on: from the mesh seam points (distance in the texture), or
		// from the bottom / top edge when the meshes gave none. Made on a coarse grid, read back smoothly.
		struct SeamField
		{
			static constexpr int kN = 160;
			std::vector<float> w;

			SeamField(const Seam& a_s)
			{
				w.assign(kN * kN, 0.0f);
				const float width = std::clamp(a_s.width, 0.005f, 1.0f);
				const std::size_t pts = a_s.uv.size() / 2;
				for (int j = 0; j < kN; ++j) {
					const float v = (j + 0.5f) / kN;
					for (int i = 0; i < kN; ++i) {
						const float u = (i + 0.5f) / kN;
						float d;
						if (pts > 0) {
							float best = 1e9f;
							for (std::size_t k = 0; k < pts; ++k) {
								const float du = u - a_s.uv[2 * k];
								const float dv = v - a_s.uv[2 * k + 1];
								best = std::min(best, du * du + dv * dv);
							}
							d = std::sqrt(best);
						} else {
							d = a_s.fromBottom ? 1.0f - v : v;
						}
						float t = std::clamp(1.0f - d / width, 0.0f, 1.0f);
						w[j * kN + i] = t * t * (3.0f - 2.0f * t);  // smoothstep
					}
				}
			}

			float At(float a_u, float a_v) const
			{
				const float x = std::clamp(a_u * kN - 0.5f, 0.0f, kN - 1.001f);
				const float y = std::clamp(a_v * kN - 0.5f, 0.0f, kN - 1.001f);
				const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
				const float fx = x - x0, fy = y - y0;
				const float a = w[y0 * kN + x0], b = w[y0 * kN + x0 + 1];
				const float c = w[(y0 + 1) * kN + x0], d = w[(y0 + 1) * kN + x0 + 1];
				return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
			}
		};

		void Neck(DirectX::ScratchImage& a_img, const Seam& a_s, const std::array<float, 3>& a_mult, float a_sat)
		{
			if (std::fabs(a_mult[0] - 1.0f) < 0.001f && std::fabs(a_mult[1] - 1.0f) < 0.001f && std::fabs(a_mult[2] - 1.0f) < 0.001f &&
				std::fabs(a_sat - 1.0f) < 0.001f) {
				return;
			}
			const SeamField field(a_s);
			const DirectX::Image* img = a_img.GetImage(0, 0, 0);
			const float w = static_cast<float>(img->width);
			const float h = static_cast<float>(img->height);
			for (std::size_t y = 0; y < img->height; ++y) {
				const float v = (static_cast<float>(y) + 0.5f) / h;
				std::uint8_t* p = img->pixels + y * img->rowPitch;
				for (std::size_t x = 0; x < img->width; ++x, p += 4) {
					const float t = field.At((static_cast<float>(x) + 0.5f) / w, v);
					if (t <= 0.0f) {
						continue;
					}
					float v[3];
					for (int c = 0; c < 3; ++c) {
						v[c] = p[c] * (1.0f + (a_mult[c] - 1.0f) * t);
					}
					const float sat = 1.0f + (a_sat - 1.0f) * t;
					const float l = 0.299f * v[0] + 0.587f * v[1] + 0.114f * v[2];
					for (int c = 0; c < 3; ++c) {
						p[c] = static_cast<std::uint8_t>(std::clamp(l + (v[c] - l) * sat, 0.0f, 255.0f) + 0.5f);
					}
				}
			}
		}

		// small average around a point, so single pores or freckles do not decide a seam point
		void SampleAvg(const DirectX::Image& a_img, float a_u, float a_v, std::uint8_t a_out[4])
		{
			const float d = 2.0f / static_cast<float>(std::max<std::size_t>(a_img.width, 1));
			int sum[4]{};
			static constexpr float kOff[5][2]{ { 0, 0 }, { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
			for (auto& o : kOff) {
				const float u = std::clamp(a_u + o[0] * d, 0.0f, 0.9999f);
				const float v = std::clamp(a_v + o[1] * d, 0.0f, 0.9999f);
				const auto* px = PixelAt(a_img, u, v);
				for (int c = 0; c < 4; ++c) {
					sum[c] += px[c];
				}
			}
			for (int c = 0; c < 4; ++c) {
				a_out[c] = static_cast<std::uint8_t>(sum[c] / 5);
			}
		}

		// average skin colour of the body as the shader draws it, after our recolour
		std::optional<std::array<float, 3>> BodyAverage(const DirectX::Image& a_body, const Match& a_m)
		{
			const Curve curve(a_m.bodyParams);
			double sum[3]{};
			int n = 0;
			float px[3];
			for (int j = 0; j < kGrid; ++j) {
				for (int i = 0; i < kGrid; ++i) {
					const auto* in = PixelAt(a_body, (i + 0.5f) / kGrid, (j + 0.5f) / kGrid);
					if (in[0] + in[1] + in[2] < 15) {
						continue;  // empty texture area
					}
					curve.Apply(in, px);
					for (int c = 0; c < 3; ++c) {
						sum[c] += Skin(px[c], a_m.bodyTint[c]);
					}
					++n;
				}
			}
			if (n < 16) {
				return std::nullopt;
			}
			return std::array<float, 3>{ float(sum[0] / n), float(sum[1] / n), float(sum[2] / n) };
		}

		// per channel: the multiplier for the face texture that gives the face the body's average
		std::array<float, 3> FaceCorrection(const DirectX::Image& a_face, const DirectX::Image* a_tint, const Params& a_faceParams,
			const Match& a_m, const std::array<float, 3>& a_target)
		{
			const Curve curve(a_faceParams);
			std::optional<Curve> tintCurve;
			if (a_m.tintRecolored) {
				tintCurve.emplace(a_m.tintParams);
			}
			std::vector<std::array<float, 6>> pts;  // texture r,g,b + tint r,g,b
			pts.reserve(kGrid * kGrid);
			float px[3];
			for (int j = 0; j < kGrid; ++j) {
				for (int i = 0; i < kGrid; ++i) {
					const float u = (i + 0.5f) / kGrid;
					const float v = (j + 0.5f) / kGrid;
					const auto* in = PixelAt(a_face, u, v);
					if (in[0] + in[1] + in[2] < 15) {
						continue;
					}
					curve.Apply(in, px);
					std::array<float, 6> p{ px[0], px[1], px[2], a_m.faceTintFallback[0], a_m.faceTintFallback[1], a_m.faceTintFallback[2] };
					if (a_tint) {
						const auto* t = PixelAt(*a_tint, u, v);
						if (tintCurve) {
							float tc[3];
							tintCurve->Apply(t, tc);  // the recoloured makeup is what the shader will use
							p[3] = tc[0];
							p[4] = tc[1];
							p[5] = tc[2];
						} else {
							p[3] = t[0] / 255.0f;
							p[4] = t[1] / 255.0f;
							p[5] = t[2] / 255.0f;
						}
					}
					pts.push_back(p);
				}
			}
			std::array<float, 3> k{ 1, 1, 1 };
			if (pts.size() < 16) {
				return k;
			}
			for (int c = 0; c < 3; ++c) {
				auto mean = [&](float a_k) {
					double s = 0;
					for (auto& p : pts) {
						s += Skin(std::min(1.0f, p[c] * a_k), p[3 + c]);
					}
					return s / pts.size();
				};
				// the shader result only grows with brightness, so halving the range works
				float lo = std::log(0.2f), hi = std::log(5.0f);
				for (int it = 0; it < 20; ++it) {
					const float mid = 0.5f * (lo + hi);
					(mean(std::exp(mid)) < a_target[c] ? lo : hi) = mid;
				}
				const float full = std::exp(0.5f * (lo + hi));
				k[c] = std::pow(full, std::clamp(a_m.strength, 0.0f, 1.0f));
			}
			return k;
		}

		// head texture settings as they will really be used: exact colour solved, face match applied
		Params Prepare(const DirectX::Image& a_src, const Params& a_p, const Match& a_m, const DirectX::Image* a_body,
			const DirectX::Image* a_tint, const std::string& a_path, bool a_log)
		{
			Params params = ResolveExact(a_src, a_p, a_log ? a_path.c_str() : "");
			if (a_m.on && a_m.strength > 0.0f && a_body) {
				Match m = a_m;
				m.bodyParams = ResolveExact(*a_body, m.bodyParams, a_log ? "(body, for the face match)" : "");  // the body as it will really look
				if (auto target = BodyAverage(*a_body, m)) {
					const auto k = FaceCorrection(a_src, a_tint, params, a_m, *target);
					for (int c = 0; c < 3; ++c) {
						params.color[c] *= k[c];
					}
					if (a_log) {
						logger::info("Face match {}: x {:.2f} {:.2f} {:.2f}{}", a_path, k[0], k[1], k[2], a_tint ? "" : " (no tint file)");
					}
				}
			}
			for (int c = 0; c < 3; ++c) {
				params.color[c] *= params.after[c];
			}
			params.saturation *= params.afterSaturation;
			if (a_log && (params.after[0] != 1.0f || params.after[1] != 1.0f || params.after[2] != 1.0f || params.afterSaturation != 1.0f)) {
				logger::info("Head against the body {}: x {:.3f} {:.3f} {:.3f}, saturation x {:.3f}", a_path, params.after[0], params.after[1],
					params.after[2], params.afterSaturation);
			}
			return params;
		}

		// auto neck: per channel, the factor for the head's seam colour that makes it the body's seam
		// colour, both as the skin shader draws them
		std::optional<std::array<float, 3>> AutoNeck(const DirectX::Image& a_body, const Params& a_bodyP, const float a_bodyTint[3],
			const DirectX::Image& a_head, const Params& a_headP, const DirectX::Image* a_tint, const float a_tintFallback[3],
			const std::vector<float>& a_pairs)
		{
			const Curve bodyCurve(a_bodyP);
			const Curve headCurve(a_headP);
			std::vector<std::array<float, 9>> pts;  // head rgb, head tint rgb, body drawn rgb
			const std::size_t n = a_pairs.size() / 4;
			pts.reserve(n);
			for (std::size_t k = 0; k < n; ++k) {
				const float hu = a_pairs[4 * k], hv = a_pairs[4 * k + 1], bu = a_pairs[4 * k + 2], bv = a_pairs[4 * k + 3];
				std::uint8_t hin[4], bin[4];
				SampleAvg(a_head, hu, hv, hin);
				SampleAvg(a_body, bu, bv, bin);
				if (hin[0] + hin[1] + hin[2] < 15 || bin[0] + bin[1] + bin[2] < 15) {
					continue;  // empty texture area
				}
				float hp[3], bp[3];
				headCurve.Apply(hin, hp);
				bodyCurve.Apply(bin, bp);
				std::array<float, 9> p{ hp[0], hp[1], hp[2], a_tintFallback[0], a_tintFallback[1], a_tintFallback[2], 0, 0, 0 };
				if (a_tint) {
					std::uint8_t t[4];
					SampleAvg(*a_tint, hu, hv, t);
					p[3] = t[0] / 255.0f;
					p[4] = t[1] / 255.0f;
					p[5] = t[2] / 255.0f;
				}
				for (int c = 0; c < 3; ++c) {
					p[6 + c] = Skin(bp[c], a_bodyTint[c]);
				}
				pts.push_back(p);
			}
			if (pts.size() < 8) {
				return std::nullopt;
			}
			std::array<float, 3> k{ 1, 1, 1 };
			for (int c = 0; c < 3; ++c) {
				double target = 0;
				for (auto& p : pts) {
					target += p[6 + c];
				}
				target /= pts.size();
				auto mean = [&](float a_k) {
					double s = 0;
					for (auto& p : pts) {
						s += Skin(std::min(1.0f, p[c] * a_k), p[3 + c]);
					}
					return s / pts.size();
				};
				float lo = std::log(0.5f), hi = std::log(2.0f);
				for (int it = 0; it < 20; ++it) {
					const float mid = 0.5f * (lo + hi);
					(mean(std::exp(mid)) < target ? lo : hi) = mid;
				}
				k[c] = std::clamp(std::exp(0.5f * (lo + hi)), 0.6f, 1.6f);
			}
			return k;
		}

		// game thread: make the GPU texture and show it through the slot
		// put the slot's texture on one of its materials (main thread)
		void ShowOn(Slot& a_s, const Slot::User& a_u)
		{
			if (!a_u.owner || a_u.owner->material != a_u.ours || !a_u.ours) {
				return;  // the part got another material since (reset, rebuilt)
			}
			auto mat = static_cast<RE::BSLightingShaderMaterialBase*>(a_u.ours);
			const bool faceGen = mat->GetFeature() == RE::BSShaderMaterial::Feature::kFaceGen;
			auto fg = static_cast<RE::BSLightingShaderMaterialFacegen*>(mat);
			switch (a_s.field) {
			case kDiffuse:
				mat->diffuseTexture = a_s.tex;
				break;
			case kNormal:
				mat->normalTexture = a_s.tex;
				break;
			case kRimSoft:
				mat->rimSoftLightingTexture = a_s.tex;
				break;
			case kSpecBack:
				mat->specularBackLightingTexture = a_s.tex;
				break;
			case kFaceTintTex:
				if (faceGen) {
					fg->tintTexture = a_s.tex;
				}
				break;
			case kFaceDetail:
				if (faceGen) {
					fg->detailTexture = a_s.tex;
				}
				break;
			case kFaceSubsurface:
				if (faceGen) {
					fg->subsurfaceTexture = a_s.tex;
				}
				break;
			default:
				break;
			}
		}

		bool SameKey(const Slot& a_s, const std::string& a_path, const Params& a_params, const Match& a_match, int a_field, const Seam& a_seam)
		{
			return a_s.used && a_s.field == a_field && a_s.keyPath == a_path && a_s.keyParams == a_params && a_s.keyMatch == a_match &&
			       a_s.keySeam == a_seam;
		}

		bool HasUser(const Slot& a_s, RE::BSShaderMaterial* a_ours)
		{
			return std::ranges::any_of(a_s.users, [&](const Slot::User& a_u) { return a_u.ours == a_ours; });
		}

		void Finish(int a_slot, std::uint32_t a_generation, std::shared_ptr<DirectX::ScratchImage> a_mips, std::string a_path)
		{
			auto task = SKSE::GetTaskInterface();
			if (!task) {
				return;
			}
			task->AddTask([a_slot, a_generation, mips = std::move(a_mips), path = std::move(a_path)]() {
				auto& s = g_slots[a_slot];
				if (!s.used || s.generation != a_generation || !s.tex || !s.tex->rendererTexture) {
					return;  // a newer request or a release came first
				}
				auto device = reinterpret_cast<ID3D11Device*>(RE::BSGraphics::Renderer::GetDevice());
				if (!device) {
					return;
				}
				ID3D11ShaderResourceView* srv = nullptr;
				if (FAILED(DirectX::CreateShaderResourceView(device, mips->GetImages(), mips->GetImageCount(), mips->GetMetadata(), &srv)) || !srv) {
					SetError("The GPU texture could not be made for " + path + " (out of video memory?)");
					return;
				}
				ID3D11Resource* res = nullptr;
				srv->GetResource(&res);  // adds a reference that the slot keeps

				const auto& m = mips->GetMetadata();
				auto rt = s.tex->rendererTexture;
				rt->texture = reinterpret_cast<REX::W32::ID3D11Resource*>(res);
				rt->resourceView = reinterpret_cast<REX::W32::ID3D11ShaderResourceView*>(srv);
				rt->width = static_cast<std::uint16_t>(m.width);
				rt->height = static_cast<std::uint16_t>(m.height);
				rt->mips = static_cast<std::uint8_t>(m.mipLevels);
				if (s.ourSrv) {
					s.ourSrv->Release();
				}
				if (s.ourRes) {
					s.ourRes->Release();
				}
				s.ourRes = res;
				s.ourSrv = srv;

				s.ready = true;
				for (auto& u : s.users) {
					ShowOn(s, u);
				}
			});
		}

		void Process(const Job& a_job)
		{
			if (g_clearCache.exchange(false)) {
				g_cache.clear();
			}
			auto self = Decode(a_job.path, a_job.file);
			if (!self) {
				return;
			}
			// every image is held here, so the small cache can not drop one we still use
			auto get = [&](const std::string& a_path) -> std::shared_ptr<DirectX::ScratchImage> {
				if (a_path.empty()) {
					return nullptr;
				}
				if (a_path == a_job.path) {
					return self;
				}
				auto it = a_job.files.find(a_path);
				return Decode(a_path, it != a_job.files.end() ? it->second : nullptr);
			};
			auto img = [](const std::shared_ptr<DirectX::ScratchImage>& a_s) -> const DirectX::Image* {
				return a_s ? a_s->GetImage(0, 0, 0) : nullptr;
			};
			const DirectX::Image* src = img(self);

			std::shared_ptr<DirectX::ScratchImage> body, tint;
			if (a_job.match.on && a_job.match.strength > 0.0f) {
				body = get(a_job.match.bodyPath);
				tint = get(a_job.match.faceTintPath);
			}
			const Params params = Prepare(*src, a_job.params, a_job.match, img(body), img(tint), a_job.path, true);

			// neck seam
			const Seam& seam = a_job.seam;
			std::array<float, 3> neck{ 1, 1, 1 };
			float neckSat = 1.0f;
			if (std::fabs(seam.exponent) > 0.001f) {
				neckSat = std::pow(std::clamp(seam.saturation, 0.3f, 3.0f), seam.exponent);
				float m[3]{ seam.mult[0], seam.mult[1], seam.mult[2] };
				if (seam.autoOn && seam.pairs.size() >= 32) {
					auto sb = get(seam.bodyPath);
					auto sh = get(seam.headPath);
					if (sb && sh) {
						Params bodyP = ResolveExact(*img(sb), seam.bodyParams);
						Params headP = params;
						if (seam.headPath != a_job.path) {  // body texture: work out how the head will look
							auto hb = seam.headMatch.on ? get(seam.headMatch.bodyPath) : nullptr;
							auto ht = seam.headMatch.on ? get(seam.headMatch.faceTintPath) : nullptr;
							headP = Prepare(*img(sh), seam.headParams, seam.headMatch, img(hb), img(ht), seam.headPath, false);
						}
						auto st = get(seam.headTintPath);
						if (auto k = AutoNeck(*img(sb), bodyP, seam.bodyTint, *img(sh), headP, img(st), seam.headTintFallback, seam.pairs)) {
							for (int c = 0; c < 3; ++c) {
								m[c] *= (*k)[c];
							}
							logger::info("Auto neck {}: head x {:.2f} {:.2f} {:.2f} ({} seam points)", a_job.path, (*k)[0], (*k)[1], (*k)[2], seam.pairs.size() / 4);
						} else {
							logger::info("Auto neck {}: not enough seam points with colour", a_job.path);
						}
					}
				}
				for (int c = 0; c < 3; ++c) {
					neck[c] = std::pow(std::clamp(m[c], 0.2f, 5.0f), seam.exponent);
				}
				logger::info("Neck seam {}: x {:.2f} {:.2f} {:.2f}, {}", a_job.path, neck[0], neck[1], neck[2],
					seam.uv.empty() ? (seam.fromBottom ? "bottom edge" : "top edge") : std::format("{} mesh seam points", seam.uv.size() / 2));
			}

			DirectX::ScratchImage coloured;
			if (a_job.params.copy) {
				if (FAILED(coloured.InitializeFromImage(*src))) {
					SetError("Out of memory for " + a_job.path);
					return;
				}
			} else if (a_job.params.dye) {
				Dye(*src, coloured, a_job.params, a_job.path);
			} else {
				Recolour(*src, coloured, params);
			}
			Detail(coloured, params.detail, params.detailSize);
			Neck(coloured, seam, neck, neckSat);

			auto mips = std::make_shared<DirectX::ScratchImage>();
			if (FAILED(DirectX::GenerateMipMaps(*coloured.GetImage(0, 0, 0), kFilter, 0, *mips))) {
				SetError("Could not make mipmaps for " + a_job.path);
				return;
			}
			Finish(a_job.slot, a_job.generation, std::move(mips), a_job.path);
		}

		void WorkerLoop(std::stop_token a_stop)
		{
			const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
			while (!a_stop.stop_requested()) {
				Job job;
				{
					std::unique_lock lock(g_jobLock);
					if (!g_jobCv.wait(lock, a_stop, [] { return !g_jobs.empty(); })) {
						break;
					}
					auto it = g_jobs.begin();
					job = std::move(it->second);
					g_jobs.erase(it);
					++g_busy;
				}
				try {
					Process(job);
				} catch (const std::exception& e) {
					SetError(std::string("Texture worker: ") + e.what());
				} catch (...) {
					SetError("Texture worker: unknown error");
				}
				--g_busy;
			}
			if (com) {
				CoUninitialize();
			}
		}

		File ReadFile(const std::string& a_path)
		{
			if (a_path.empty()) {
				return nullptr;
			}
			if (auto it = g_files.find(a_path); it != g_files.end()) {
				return it->second;
			}
			if (a_path.size() > 2 && a_path[1] == ':') {
				// a full path (a head texture the user typed in): read it straight from disk
				std::ifstream in(std::filesystem::path(a_path), std::ios::binary | std::ios::ate);
				if (!in) {
					return nullptr;
				}
				const auto size = static_cast<std::size_t>(in.tellg());
				if (size < 128 || size > 512u * 1024u * 1024u) {
					return nullptr;
				}
				auto data = std::make_shared<std::vector<std::uint8_t>>(size);
				in.seekg(0);
				if (!in.read(reinterpret_cast<char*>(data->data()), static_cast<std::streamsize>(size))) {
					return nullptr;
				}
				g_files[a_path] = data;
				return data;
			}
			RE::BSResourceNiBinaryStream stream(a_path);
			if (!stream.good() || !stream.stream.get()) {
				return nullptr;
			}
			const std::uint32_t size = stream.stream->totalSize;
			if (size < 128 || size > 512u * 1024u * 1024u) {
				return nullptr;
			}
			auto data = std::make_shared<std::vector<std::uint8_t>>(size);
			if (!stream.read(reinterpret_cast<char*>(data->data()), size)) {
				return nullptr;
			}
			if (g_files.size() > 24) {
				g_files.clear();
			}
			g_files[a_path] = data;
			return data;
		}

		bool EnsureInit()
		{
			if (g_initState != 0) {
				return g_initState > 0;
			}
			int ok = 0;
			for (int i = 0; i < kSlots; ++i) {
				const auto path = std::format("textures\\FMPostRacemenu\\slot{:02}.dds", i);
				RE::NiPointer<RE::NiTexture> tex;
				RE::BSShaderManager::GetTexture(path.c_str(), true, tex, false);
				auto src = netimmerse_cast<RE::NiSourceTexture*>(tex.get());
				if (!src || !src->rendererTexture || !src->rendererTexture->resourceView) {
					continue;
				}
				auto& s = g_slots[i];
				s.tex.reset(src);
				s.placeholderRes = src->rendererTexture->texture;
				s.placeholderSrv = src->rendererTexture->resourceView;
				s.placeholderW = src->rendererTexture->width;
				s.placeholderH = src->rendererTexture->height;
				s.placeholderMips = src->rendererTexture->mips;
				++ok;
			}
			logger::info("Texture mode: {} of {} slots ready", ok, kSlots);
			if (ok == 0) {
				g_initState = -1;
				SetError("Texture mode is off: the slot textures (textures\\FMPostRacemenu\\slot00.dds ...) were not found. Is the whole mod installed?");
				return false;
			}
			g_initState = 1;
			g_worker = new std::jthread(WorkerLoop);
			return true;
		}
	}

	std::string NormalizePath(std::string a_path)
	{
		std::ranges::replace(a_path, '/', '\\');
		std::string lower = a_path;
		std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		if (lower.starts_with("data\\")) {
			a_path.erase(0, 5);
			lower.erase(0, 5);
		}
		if (!lower.starts_with("textures\\")) {
			a_path = "textures\\" + a_path;
		}
		return a_path;
	}

	bool Request(RE::BSLightingShaderProperty* a_lsp, RE::BSShaderMaterial* a_ours, const std::string& a_path,
		const Params& a_params, const Match& a_match, int& a_slot, int a_field, const Seam& a_seam)
	{
		if (!EnsureInit()) {
			return false;
		}
		auto file = ReadFile(a_path);
		if (!file) {
			SetError("Could not open " + a_path);
			return false;
		}
		// already showing exactly this? nothing to do
		if (a_slot >= 0 && a_slot < kSlots && SameKey(g_slots[a_slot], a_path, a_params, a_match, a_field, a_seam)) {
			auto& cur = g_slots[a_slot];
			if (!HasUser(cur, a_ours)) {
				cur.users.push_back({ RE::NiPointer<RE::BSLightingShaderProperty>(a_lsp), a_ours });
				if (cur.ready) {
					ShowOn(cur, cur.users.back());
				}
			}
			return true;
		}
		// another part already makes this texture: share its slot
		for (int i = 0; i < kSlots; ++i) {
			auto& other = g_slots[i];
			if (i == a_slot || !SameKey(other, a_path, a_params, a_match, a_field, a_seam)) {
				continue;
			}
			if (a_slot >= 0) {
				Release(a_slot, a_ours);
			}
			other.users.push_back({ RE::NiPointer<RE::BSLightingShaderProperty>(a_lsp), a_ours });
			if (other.ready) {
				ShowOn(other, other.users.back());
			}
			a_slot = i;
			return true;
		}
		// the current slot is shared with parts that keep the old settings: leave it to them
		if (a_slot >= 0 && a_slot < kSlots && g_slots[a_slot].users.size() > 1) {
			Release(a_slot, a_ours);
			a_slot = -1;
		}
		if (a_slot < 0) {
			for (int i = 0; i < kSlots; ++i) {
				if (!g_slots[i].used && g_slots[i].tex) {
					a_slot = i;
					break;
				}
			}
			if (a_slot < 0) {
				SetError("All texture slots are in use. Reset a character first.");
				return false;
			}
		}

		auto& s = g_slots[a_slot];
		s.used = true;
		s.users.clear();
		s.users.push_back({ RE::NiPointer<RE::BSLightingShaderProperty>(a_lsp), a_ours });
		s.field = a_field;
		s.keyPath = a_path;
		s.keyParams = a_params;
		s.keyMatch = a_match;
		s.keySeam = a_seam;
		s.ready = false;
		++s.generation;

		Job job;
		job.slot = a_slot;
		job.generation = s.generation;
		job.path = a_path;
		job.file = std::move(file);
		job.params = a_params;
		job.match = a_match;
		job.seam = a_seam;
		auto need = [&](std::string& a_p) {
			if (a_p.empty() || a_p == a_path || job.files.contains(a_p)) {
				return;
			}
			if (auto f = ReadFile(a_p)) {
				job.files[a_p] = std::move(f);
			} else {
				a_p.clear();  // no file (the player's tint is made in game): measured without it
			}
		};
		if (job.match.on) {
			need(job.match.bodyPath);
			need(job.match.faceTintPath);
		}
		if (job.seam.autoOn) {
			need(job.seam.bodyPath);
			need(job.seam.headPath);
			need(job.seam.headTintPath);
			if (job.seam.headMatch.on) {
				need(job.seam.headMatch.bodyPath);
				need(job.seam.headMatch.faceTintPath);
			}
		}
		{
			std::lock_guard lock(g_jobLock);
			g_jobs[a_slot] = std::move(job);
		}
		g_jobCv.notify_one();
		return true;
	}

	void Release(int a_slot, RE::BSShaderMaterial* a_ours)
	{
		if (a_slot < 0 || a_slot >= kSlots) {
			return;
		}
		if (a_ours) {
			auto& users = g_slots[a_slot].users;
			std::erase_if(users, [&](const Slot::User& a_u) { return a_u.ours == a_ours; });
			if (!users.empty()) {
				return;  // still shown on other parts
			}
		}
		{
			std::lock_guard lock(g_jobLock);
			g_jobs.erase(a_slot);
		}
		auto& s = g_slots[a_slot];
		++s.generation;  // drop work that is still on its way
		s.used = false;
		s.users.clear();
		s.ready = false;
		s.keyPath.clear();
		s.keyParams = Params{};
		s.keyMatch = Match{};
		s.keySeam = Seam{};
		s.field = kDiffuse;
		if (s.tex && s.tex->rendererTexture) {
			auto rt = s.tex->rendererTexture;
			rt->texture = s.placeholderRes;
			rt->resourceView = s.placeholderSrv;
			rt->width = s.placeholderW;
			rt->height = s.placeholderH;
			rt->mips = s.placeholderMips;
		}
		if (s.ourSrv) {
			s.ourSrv->Release();
			s.ourSrv = nullptr;
		}
		if (s.ourRes) {
			s.ourRes->Release();
			s.ourRes = nullptr;
		}
	}

	bool LooseFileExists(const std::string& a_dataPath)
	{
		static std::map<std::string, bool> cache;
		if (auto it = cache.find(a_dataPath); it != cache.end()) {
			return it->second;
		}
		std::error_code ec;
		const bool ok = std::filesystem::is_regular_file(std::filesystem::path("Data") / a_dataPath, ec);
		if (cache.size() > 4096) {
			cache.clear();
		}
		cache[a_dataPath] = ok;
		return ok;
	}

	bool IsSlotTexture(RE::NiSourceTexture* a_tex)
	{
		if (!a_tex) {
			return false;
		}
		for (auto& s : g_slots) {
			if (s.tex.get() == a_tex) {
				return true;
			}
		}
		return false;
	}

	int FreeSlots()
	{
		if (g_initState < 0) {
			return 0;
		}
		if (g_initState == 0) {
			return kSlots;
		}
		int n = 0;
		for (auto& s : g_slots) {
			if (s.tex && !s.used) {
				++n;
			}
		}
		return n;
	}

	int Pending()
	{
		std::lock_guard lock(g_jobLock);
		return static_cast<int>(g_jobs.size()) + g_busy.load();
	}

	std::string LastError()
	{
		std::lock_guard lock(g_errLock);
		return g_lastError;
	}

	void ClearError()
	{
		std::lock_guard lock(g_errLock);
		g_lastError.clear();
	}

	void ClearCache()
	{
		g_clearCache = true;
		g_files.clear();
	}
}
