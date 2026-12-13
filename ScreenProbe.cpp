#include "ScreenProbe.h"

#include <d3d11.h>
#include <dxgi.h>

namespace FMST::Probe
{
	namespace
	{
		constexpr int kSpots = 2;
		constexpr int kBox = 9;  // read a 9 x 9 pixel box around the spot

		struct Spot
		{
			bool wanted{ false };
			bool copied{ false };
			bool ready{ false };
			float x{ 0 }, y{ 0 };
			int waited{ 0 };
			ID3D11Texture2D* staging{ nullptr };
			DXGI_FORMAT format{ DXGI_FORMAT_UNKNOWN };
			UINT w{ 0 }, h{ 0 };
			float rgb[3]{};
			std::uint64_t frame{ 0 };
		};
		Spot g_spots[kSpots];
		std::uint64_t g_frame{ 0 };
		std::string g_error;

		float Half(std::uint16_t a_h)
		{
			const std::uint32_t exp = (a_h >> 10) & 0x1F;
			const std::uint32_t man = a_h & 0x3FF;
			float f = exp == 0 ? std::ldexp(static_cast<float>(man), -24) :
			          exp == 31 ? 0.0f :
			                      std::ldexp(static_cast<float>(man | 0x400), static_cast<int>(exp) - 25);
			return (a_h & 0x8000) ? -f : f;
		}

		void Release(Spot& a_s)
		{
			if (a_s.staging) {
				a_s.staging->Release();
				a_s.staging = nullptr;
			}
		}

		bool Copy(Spot& a_s, float a_displayW, float a_displayH)
		{
			auto window = RE::BSGraphics::Renderer::GetCurrentRenderWindow();
			auto device = reinterpret_cast<ID3D11Device*>(RE::BSGraphics::Renderer::GetDevice());
			if (!window || !window->swapChain || !device) {
				g_error = "The game's screen could not be reached.";
				return false;
			}
			auto swap = reinterpret_cast<IDXGISwapChain*>(window->swapChain);
			ID3D11Texture2D* back = nullptr;
			if (FAILED(swap->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) || !back) {
				g_error = "The game's screen image could not be read.";
				return false;
			}
			D3D11_TEXTURE2D_DESC desc{};
			back->GetDesc(&desc);
			if (desc.SampleDesc.Count > 1) {
				back->Release();
				g_error = "The screen uses multisampling (MSAA); reading it is not supported.";
				return false;
			}
			// menu coordinates -> back buffer pixels
			const float sx = a_displayW > 0 ? desc.Width / a_displayW : 1.0f;
			const float sy = a_displayH > 0 ? desc.Height / a_displayH : 1.0f;
			const int cx = static_cast<int>(a_s.x * sx);
			const int cy = static_cast<int>(a_s.y * sy);
			const int x0 = std::clamp(cx - kBox / 2, 0, static_cast<int>(desc.Width) - kBox);
			const int y0 = std::clamp(cy - kBox / 2, 0, static_cast<int>(desc.Height) - kBox);

			Release(a_s);
			D3D11_TEXTURE2D_DESC sd{};
			sd.Width = kBox;
			sd.Height = kBox;
			sd.MipLevels = 1;
			sd.ArraySize = 1;
			sd.Format = desc.Format;
			sd.SampleDesc.Count = 1;
			sd.Usage = D3D11_USAGE_STAGING;
			sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			if (FAILED(device->CreateTexture2D(&sd, nullptr, &a_s.staging))) {
				back->Release();
				g_error = "Could not make a texture to read the screen.";
				return false;
			}
			ID3D11DeviceContext* ctx = nullptr;
			device->GetImmediateContext(&ctx);
			D3D11_BOX box{ static_cast<UINT>(x0), static_cast<UINT>(y0), 0, static_cast<UINT>(x0 + kBox), static_cast<UINT>(y0 + kBox), 1 };
			ctx->CopySubresourceRegion(a_s.staging, 0, 0, 0, 0, back, 0, &box);
			ctx->Release();
			back->Release();
			a_s.format = desc.Format;
			a_s.w = kBox;
			a_s.h = kBox;
			return true;
		}

		// average of the box, as display values 0..1; false while the GPU is still busy
		bool Read(Spot& a_s)
		{
			auto device = reinterpret_cast<ID3D11Device*>(RE::BSGraphics::Renderer::GetDevice());
			ID3D11DeviceContext* ctx = nullptr;
			device->GetImmediateContext(&ctx);
			D3D11_MAPPED_SUBRESOURCE map{};
			const HRESULT hr = ctx->Map(a_s.staging, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &map);
			if (hr == DXGI_ERROR_WAS_STILL_DRAWING) {
				ctx->Release();
				return false;
			}
			if (FAILED(hr)) {
				ctx->Release();
				g_error = "Could not read the screen copy.";
				a_s.wanted = false;
				return false;
			}
			double sum[3]{};
			int n = 0;
			for (UINT y = 0; y < a_s.h; ++y) {
				const auto* row = static_cast<const std::uint8_t*>(map.pData) + y * map.RowPitch;
				for (UINT x = 0; x < a_s.w; ++x) {
					float c[3]{};
					switch (a_s.format) {
					case DXGI_FORMAT_R8G8B8A8_UNORM:
					case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
					case DXGI_FORMAT_R8G8B8A8_TYPELESS:
						for (int k = 0; k < 3; ++k) {
							c[k] = row[x * 4 + k] / 255.0f;
						}
						break;
					case DXGI_FORMAT_B8G8R8A8_UNORM:
					case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
					case DXGI_FORMAT_B8G8R8A8_TYPELESS:
					case DXGI_FORMAT_B8G8R8X8_UNORM:
						c[0] = row[x * 4 + 2] / 255.0f;
						c[1] = row[x * 4 + 1] / 255.0f;
						c[2] = row[x * 4 + 0] / 255.0f;
						break;
					case DXGI_FORMAT_R10G10B10A2_UNORM:
					case DXGI_FORMAT_R10G10B10A2_TYPELESS: {
						std::uint32_t v;
						std::memcpy(&v, row + x * 4, 4);
						c[0] = (v & 0x3FF) / 1023.0f;
						c[1] = ((v >> 10) & 0x3FF) / 1023.0f;
						c[2] = ((v >> 20) & 0x3FF) / 1023.0f;
						break;
					}
					case DXGI_FORMAT_R16G16B16A16_FLOAT:
					case DXGI_FORMAT_R16G16B16A16_TYPELESS: {
						std::uint16_t v[4];
						std::memcpy(v, row + x * 8, 8);
						for (int k = 0; k < 3; ++k) {
							c[k] = std::clamp(Half(v[k]), 0.0f, 16.0f);
						}
						break;
					}
					default:
						ctx->Unmap(a_s.staging, 0);
						ctx->Release();
						g_error = std::format("Unknown screen format {}.", static_cast<int>(a_s.format));
						a_s.wanted = false;
						return false;
					}
					for (int k = 0; k < 3; ++k) {
						sum[k] += c[k];
					}
					n++;
				}
			}
			ctx->Unmap(a_s.staging, 0);
			ctx->Release();
			for (int k = 0; k < 3; ++k) {
				a_s.rgb[k] = static_cast<float>(sum[k] / std::max(n, 1));
			}
			return true;
		}
	}

	void Request(int a_index, float a_x, float a_y)
	{
		if (a_index < 0 || a_index >= kSpots) {
			return;
		}
		auto& s = g_spots[a_index];
		s.wanted = true;
		s.copied = false;
		s.ready = false;
		s.x = a_x;
		s.y = a_y;
		s.waited = 0;
		g_error.clear();
	}

	void Tick(float a_displayW, float a_displayH)
	{
		g_frame++;
		for (auto& s : g_spots) {
			if (!s.wanted) {
				continue;
			}
			if (!s.copied) {
				if (Copy(s, a_displayW, a_displayH)) {
					s.copied = true;
					s.waited = 0;
				} else {
					s.wanted = false;
				}
				continue;
			}
			if (++s.waited < 2) {
				continue;  // give the GPU a frame, so reading never stalls the game
			}
			if (Read(s)) {
				s.ready = true;
				s.wanted = false;
				s.frame = g_frame;
				Release(s);
			} else if (s.waited > 120) {
				s.wanted = false;
				g_error = "Reading the screen took too long.";
				Release(s);
			}
		}
	}

	bool Result(int a_index, float a_rgb[3], std::uint64_t* a_frame)
	{
		if (a_index < 0 || a_index >= kSpots || !g_spots[a_index].ready) {
			return false;
		}
		std::copy_n(g_spots[a_index].rgb, 3, a_rgb);
		if (a_frame) {
			*a_frame = g_spots[a_index].frame;
		}
		return true;
	}

	bool Pending()
	{
		return std::ranges::any_of(g_spots, [](const Spot& a_s) { return a_s.wanted; });
	}

	void Clear()
	{
		for (auto& s : g_spots) {
			Release(s);
			s = Spot{};
		}
	}

	std::string LastError()
	{
		return g_error;
	}
}
