#include "SkinTone.h"
#include "TextureMode.h"
#include "Assign.h"
#include "Presets.h"
#include "ValuesIO.h"
#include "SafeFile.h"
#include "Win.h"

#include <sstream>

namespace FMST
{
	namespace
	{
		// ---------------------------------------------------------------- shared with the menu thread
		std::mutex g_lock;
		Target g_target;
		std::map<RE::FormID, Values> g_values;
		std::string g_status{ "Pick the player or an NPC." };

		std::atomic<bool> g_applyQueued{ false };
		std::vector<NearbyActor> g_nearby;  // guarded by g_lock
		std::atomic<bool> g_nearbyQueued{ false };

		thread_local bool t_quiet = false;  // background repairs: log only, keep the menu's status

		void SetStatus(std::string a_text)
		{
			logger::info("{}", a_text);
			if (t_quiet) {
				return;
			}
			std::lock_guard lock(g_lock);
			g_status = std::move(a_text);
		}

		// ---------------------------------------------------------------- game thread only
		using Flag = RE::BSShaderProperty::EShaderPropertyFlag;
		using Feature = RE::BSShaderMaterial::Feature;
		using MatBase = RE::BSLightingShaderMaterialBase;
		using MatTint = RE::BSLightingShaderMaterialFacegenTint;
		using MatHair = RE::BSLightingShaderMaterialHairTint;

		// the tint colour of a skin-tint or hair-tint material (nullptr for others)
		RE::NiColor* TintOf(MatBase* a_mat)
		{
			switch (a_mat->GetFeature()) {
			case Feature::kFaceGenRGBTint:
				return &static_cast<MatTint*>(a_mat)->tintColor;
			case Feature::kHairTint:
				return &static_cast<MatHair*>(a_mat)->tintColor;
			default:
				return nullptr;
			}
		}

		// The skin values as they were before we changed them, per shader property.
		struct Original
		{
			RE::NiColor tint;
			bool hasTint{ false };
			RE::NiColor specularColor;
			float specular{ 1.0f };
			float rolloff{ 0.0f };
			float rim{ 0.0f };
			float power{ 1.0f };
			RE::BSShaderMaterial* ours{ nullptr };  // the material we put on the property

			// what we wrote last, to notice when another mod changes a value after us
			bool written{ false };
			RE::NiColor lastTint;
			RE::NiColor lastSpecColor;
			float lastSpecScale{ 0.0f };
			float lastRolloff{ 0.0f };
			float lastRim{ 0.0f };
			float lastPower{ 0.0f };
			// the factors we put on top of the base in the last write: a value another mod set is taken
			// back to a base by dividing them out, so our change is never applied twice (no drifting)
			float fTint[3]{ 1.0f, 1.0f, 1.0f };
			float fSpecColor[3]{ 1.0f, 1.0f, 1.0f };
			float fSpec{ 1.0f };
			float fRolloff{ 1.0f };
			float fRim{ 1.0f };
			float fPower{ 1.0f };

			// face only: the FaceGen material we swapped out (a copy, to put back on reset)
			bool swappedFace{ false };
			RE::BSShaderMaterial* faceMaterial{ nullptr };

			// texture mode
			int slot{ -1 };
			RE::NiPointer<RE::NiSourceTexture> origDiffuse;
			std::string diffusePath;
			bool requested{ false };
			Tex::Params lastParams;
			Tex::Match lastMatch;

			std::string lastSource;  // the file the recolour was made from (the original, or a skin set's)
			Tex::Seam lastSeam;
			bool yielded{ false };  // another mod's skin texture wins on this part ("wins over texture mods" off)
			// skin set maps (normal, soft lighting, specular, face detail, face subsurface): Field - 2
			static constexpr int kMaps = 5;
			int mapSlot[kMaps]{ -1, -1, -1, -1, -1 };
			std::string mapSource[kMaps];
			RE::NiPointer<RE::NiSourceTexture> origMap[kMaps];
			bool mapsCaptured{ false };

			// texture mode, face only: the FaceGen tint texture (makeup), when "recolour makeup" is on
			int tintSlot{ -1 };
			RE::NiPointer<RE::NiSourceTexture> origFaceTint;
			std::string faceTintPath;
			bool tintRequested{ false };
			Tex::Params lastTintParams;
		};
		std::map<RE::FormID, std::unordered_map<RE::BSLightingShaderProperty*, Original>> g_originals;
		std::map<RE::FormID, int> g_activeMode;  // the mode the character's current changes were made in

		struct Skin
		{
			RE::BSGeometry* geom{ nullptr };
			RE::BSLightingShaderProperty* lsp{ nullptr };
			bool isBody{ false };
			bool genital{ false };  // schlong / genital mesh (SOS, TNG, SPS ...): changed only when ticked
			bool isHair{ false };   // the game's hair shader: hair, brows, beard, wigs
			int hairKind{ 0 };      // 0 hair, 1 brows, 2 beard / facial hair
		};

		enum HairKind : int
		{
			kHairMain = 0,
			kHairBrows = 1,
			kHairBeard = 2,
		};

		template <class Fn>
		void Walk(RE::NiAVObject* a_obj, const Fn& a_fn, int a_depth = 0)
		{
			if (!a_obj || a_depth > 64) {
				return;
			}
			a_fn(a_obj);
			if (auto node = a_obj->AsNode()) {
				for (auto& child : node->GetChildren()) {
					Walk(child.get(), a_fn, a_depth + 1);
				}
			}
		}

		std::string NameOf(RE::Actor* a_actor)
		{
			const char* n = a_actor ? a_actor->GetName() : nullptr;
			if (n && *n) {
				return n;
			}
			return a_actor ? std::format("{:08X}", a_actor->GetFormID()) : std::string{};
		}

		float Clamp(float a_value, float a_min, float a_max)
		{
			if (!std::isfinite(a_value)) {
				return a_min;
			}
			return std::clamp(a_value, a_min, a_max);
		}

		Original Capture(MatBase* a_mat, bool a_hasTint, const RE::NiColor& a_tint)
		{
			Original o;
			o.hasTint = a_hasTint;
			o.tint = a_tint;
			o.specularColor = a_mat->specularColor;
			o.specular = a_mat->specularColorScale;
			o.rolloff = a_mat->subSurfaceLightRolloff;
			o.rim = a_mat->rimLightPower;
			o.power = a_mat->specularPower;
			return o;
		}

		bool Differs(float a_a, float a_b)
		{
			return std::fabs(a_a - a_b) > 0.002f;
		}

		bool Differs(const RE::NiColor& a_a, const RE::NiColor& a_b)
		{
			return Differs(a_a.red, a_b.red) || Differs(a_a.green, a_b.green) || Differs(a_a.blue, a_b.blue);
		}

		// Another mod (survival cold/wet tint, NiOverride, RaceMenu ...) changed a value after we wrote it:
		// take its value as the new base, so both changes show instead of fighting each other.
		float Unapply(float a_now, float a_factor)
		{
			return std::fabs(a_factor) > 0.0001f ? a_now / a_factor : a_now;
		}

		void AdoptForeign(MatBase* a_mat, Original& a_orig, const char* a_who)
		{
			if (!a_orig.written) {
				return;
			}
			std::string what;
			if (auto tintPtr = a_orig.hasTint ? TintOf(a_mat) : nullptr) {
				auto& now = *tintPtr;
				if (Differs(now, a_orig.lastTint)) {
					a_orig.tint.red = Unapply(now.red, a_orig.fTint[0]);
					a_orig.tint.green = Unapply(now.green, a_orig.fTint[1]);
					a_orig.tint.blue = Unapply(now.blue, a_orig.fTint[2]);
					what += " tint";
				}
			}
			if (Differs(a_mat->specularColor, a_orig.lastSpecColor)) {
				a_orig.specularColor.red = Unapply(a_mat->specularColor.red, a_orig.fSpecColor[0]);
				a_orig.specularColor.green = Unapply(a_mat->specularColor.green, a_orig.fSpecColor[1]);
				a_orig.specularColor.blue = Unapply(a_mat->specularColor.blue, a_orig.fSpecColor[2]);
				what += " gloss colour";
			}
			if (Differs(a_mat->specularColorScale, a_orig.lastSpecScale)) {
				a_orig.specular = Unapply(a_mat->specularColorScale, a_orig.fSpec);
				what += " gloss";
			}
			if (Differs(a_mat->subSurfaceLightRolloff, a_orig.lastRolloff)) {
				a_orig.rolloff = Unapply(a_mat->subSurfaceLightRolloff, a_orig.fRolloff);
				what += " subsurface";
			}
			if (Differs(a_mat->rimLightPower, a_orig.lastRim)) {
				a_orig.rim = Unapply(a_mat->rimLightPower, a_orig.fRim);
				what += " rim";
			}
			if (Differs(a_mat->specularPower, a_orig.lastPower)) {
				a_orig.power = Unapply(a_mat->specularPower, a_orig.fPower);
				what += " shine size";
			}
			if (!what.empty()) {
				logger::info("Compatibility: another mod changed{} on {} - taken over as the new base", what, a_who);
			}
		}

		// a_face: also use the face-only tone and colour
		// a_tint: change the tint colour (shader mode); texture mode recolours the texture instead
		void Write(MatBase* a_mat, Original& a_orig, const Values& a_v, bool a_face, bool a_tint, const char* a_who = "")
		{
			AdoptForeign(a_mat, a_orig, a_who);
			if (auto tintPtr = a_orig.hasTint ? TintOf(a_mat) : nullptr) {
				float tone = 1.0f;
				float col[3]{ 1.0f, 1.0f, 1.0f };
				if (a_tint) {
					const float op = Clamp(a_v.opacity, 0.0f, 1.0f);
					tone = Clamp(a_v.tone, 0.0f, 2.0f) * (a_face ? Clamp(a_v.faceTone, 0.0f, 2.0f) : 1.0f);
					tone = 1.0f + (tone - 1.0f) * op;
					for (int c = 0; c < 3; ++c) {
						col[c] = a_v.color[c] * (a_face ? a_v.faceColor[c] : 1.0f);
						col[c] = 1.0f + (col[c] - 1.0f) * op;
					}
				}
				tintPtr->red = Clamp(a_orig.tint.red * tone * col[0], 0.0f, 2.0f);
				tintPtr->green = Clamp(a_orig.tint.green * tone * col[1], 0.0f, 2.0f);
				tintPtr->blue = Clamp(a_orig.tint.blue * tone * col[2], 0.0f, 2.0f);
				a_orig.lastTint = *tintPtr;
				for (int c = 0; c < 3; ++c) {
					a_orig.fTint[c] = tone * col[c];
				}
			}
			a_mat->specularColor.red = Clamp(a_orig.specularColor.red * a_v.glossColor[0], 0.0f, 2.0f);
			a_mat->specularColor.green = Clamp(a_orig.specularColor.green * a_v.glossColor[1], 0.0f, 2.0f);
			a_mat->specularColor.blue = Clamp(a_orig.specularColor.blue * a_v.glossColor[2], 0.0f, 2.0f);
			const float warmth = Clamp(a_v.warmth, 0.0f, 2.0f) * (a_face ? Clamp(a_v.headWarmth, 0.0f, 3.0f) : 1.0f);
			const float rim = Clamp(a_v.rim, 0.05f, 2.0f) * (a_face ? Clamp(a_v.headRim, 0.05f, 3.0f) : 1.0f);
			a_mat->subSurfaceLightRolloff = a_orig.rolloff * warmth;
			// a higher rim power gives a thinner rim, so less rim light = a higher power
			a_mat->rimLightPower = a_orig.rim / rim;
			// gloss follows smoothness (texture mode): smooth skin gets a softer, bigger shine, sharp skin a
			// smaller, crisper one
			float shine = Clamp(a_v.shineSize, 0.1f, 4.0f);
			float gloss = Clamp(a_v.gloss, 0.0f, 3.0f) * (a_face ? Clamp(a_v.headGloss, 0.0f, 3.0f) : 1.0f);
			if (a_v.glossFollows && a_v.mode == kTextureMode) {
				const float d = Clamp(a_v.detail, -1.0f, 1.0f);
				shine *= 1.0f - 0.4f * d;
				gloss *= 1.0f + 0.1f * d;
			}
			a_mat->specularColorScale = a_orig.specular * gloss;
			// shine size: a higher specular power gives a smaller, sharper highlight
			a_mat->specularPower = Clamp(a_orig.power / shine, 1.0f, 1000.0f);

			for (int c = 0; c < 3; ++c) {
				a_orig.fSpecColor[c] = a_v.glossColor[c];
			}
			a_orig.fSpec = gloss;
			a_orig.fRolloff = warmth;
			a_orig.fRim = 1.0f / rim;
			a_orig.fPower = 1.0f / shine;

			a_orig.lastSpecColor = a_mat->specularColor;
			a_orig.lastSpecScale = a_mat->specularColorScale;
			a_orig.lastRolloff = a_mat->subSurfaceLightRolloff;
			a_orig.lastRim = a_mat->rimLightPower;
			a_orig.lastPower = a_mat->specularPower;
			a_orig.written = true;
		}

		std::string Lower(std::string a_text)
		{
			std::ranges::transform(a_text, a_text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return a_text;
		}

		// the file behind the material's diffuse texture
		std::string DiffusePath(MatBase* a_mat, RE::NiSourceTexture* a_tex)
		{
			if (a_tex && !Tex::IsSlotTexture(a_tex) && !a_tex->name.empty()) {
				return Tex::NormalizePath(a_tex->name.c_str());
			}
			if (a_mat->textureSet) {
				const char* p = a_mat->textureSet->GetTexturePath(RE::BSTextureSet::Texture::kDiffuse);
				if (p && *p) {
					return Tex::NormalizePath(p);
				}
			}
			return {};
		}

		// the face's FaceGen tint texture, if it comes from a file (NPCs; the player's is made in game)
		std::string FaceTintPath(MatBase* a_mat)
		{
			if (a_mat->GetFeature() != Feature::kFaceGen) {
				return {};
			}
			auto tex = static_cast<RE::BSLightingShaderMaterialFacegen*>(a_mat)->tintTexture.get();
			if (!tex || tex->name.empty() || Tex::IsSlotTexture(tex)) {
				return {};
			}
			auto path = Lower(tex->name.c_str());
			if (!path.ends_with(".dds")) {
				return {};
			}
			return Tex::NormalizePath(tex->name.c_str());
		}

		// puts the original texture back and frees the slot
		// ---------------------------------------------------------------- settings
		std::mutex g_settingsLock;
		Settings g_settings;

		Settings CurrentSettings()
		{
			std::lock_guard lock(g_settingsLock);
			return g_settings;
		}

		// ---------------------------------------------------------------- skin set maps
		RE::NiPointer<RE::NiSourceTexture>* MapField(MatBase* a_mat, int a_index)
		{
			const bool faceGen = a_mat->GetFeature() == Feature::kFaceGen;
			auto fg = static_cast<RE::BSLightingShaderMaterialFacegen*>(a_mat);
			switch (a_index + Tex::kNormal) {
			case Tex::kNormal:
				return &a_mat->normalTexture;
			case Tex::kRimSoft:
				return &a_mat->rimSoftLightingTexture;
			case Tex::kSpecBack:
				return &a_mat->specularBackLightingTexture;
			case Tex::kFaceDetail:
				return faceGen ? &fg->detailTexture : nullptr;
			case Tex::kFaceSubsurface:
				return faceGen ? &fg->subsurfaceTexture : nullptr;
			default:
				return nullptr;
			}
		}

		// the maps of our material copy as they were, once
		void CaptureMaps(MatBase* a_mat, Original& a_orig)
		{
			if (a_orig.mapsCaptured) {
				return;
			}
			for (int i = 0; i < Original::kMaps; ++i) {
				if (auto f = MapField(a_mat, i)) {
					a_orig.origMap[i] = *f;
				}
			}
			a_orig.mapsCaptured = true;
		}

		void DropMaps(MatBase* a_mat, Original& a_orig)
		{
			for (int i = 0; i < Original::kMaps; ++i) {
				if (a_orig.mapSlot[i] < 0) {
					continue;
				}
				if (a_mat) {
					if (auto f = MapField(a_mat, i)) {
						*f = a_orig.origMap[i];
					}
				}
				Tex::Release(a_orig.mapSlot[i], a_orig.ours);
				a_orig.mapSlot[i] = -1;
				a_orig.mapSource[i].clear();
			}
		}

		void DropFaceTint(MatBase* a_mat, Original& a_orig)
		{
			if (a_orig.tintSlot < 0) {
				return;
			}
			if (a_mat && a_orig.origFaceTint && a_mat->GetFeature() == Feature::kFaceGen) {
				static_cast<RE::BSLightingShaderMaterialFacegen*>(a_mat)->tintTexture = a_orig.origFaceTint;
			}
			Tex::Release(a_orig.tintSlot, a_orig.ours);
			a_orig.tintSlot = -1;
			a_orig.tintRequested = false;
		}

		void DropTexture(MatBase* a_mat, Original& a_orig)
		{
			DropFaceTint(a_mat, a_orig);
			DropMaps(a_mat, a_orig);
			if (a_orig.slot < 0) {
				return;
			}
			if (a_mat && a_orig.origDiffuse) {
				a_mat->diffuseTexture = a_orig.origDiffuse;
			}
			Tex::Release(a_orig.slot, a_orig.ours);
			a_orig.slot = -1;
			a_orig.requested = false;
		}

		// Our own copy of a material, so characters that share it keep theirs.
		// Careful: SetMaterial releases the material that was on the property. If nothing else holds
		// it (our previous copy, a RaceMenu/NiOverride unique material) the engine frees it right here,
		// so never keep a raw pointer to a property's material across a PutCopy / SetMaterial.
		RE::BSShaderMaterial* PutCopy(RE::BSLightingShaderProperty* a_lsp, MatBase* a_mat)
		{
			auto copy = static_cast<MatBase*>(a_mat->Create());
			if (!copy) {
				return nullptr;
			}
			copy->CopyMembers(a_mat);
			a_lsp->SetMaterial(copy, true);
			return a_lsp->material;
		}

		// FaceGen face -> skin tint material with the face's own textures, so the face uses the
		// same tint maths as the body. The FaceGen tint (makeup, baked skin tone) is not used then.
		bool SwapFaceToTint(RE::BSLightingShaderProperty* a_lsp, MatBase* a_face, MatTint* a_bodyTemplate, Original& a_orig)
		{
			auto saved = static_cast<MatBase*>(a_face->Create());
			auto tint = static_cast<MatTint*>(a_bodyTemplate->Create());
			if (!saved || !tint) {
				return false;
			}
			saved->CopyMembers(a_face);    // FaceGen -> FaceGen: same type
			tint->CopyMembers(a_bodyTemplate);  // tint -> tint: same type

			// the face's own look
			tint->texCoordOffset[0] = a_face->texCoordOffset[0];
			tint->texCoordOffset[1] = a_face->texCoordOffset[1];
			tint->texCoordScale[0] = a_face->texCoordScale[0];
			tint->texCoordScale[1] = a_face->texCoordScale[1];
			tint->specularColor = a_face->specularColor;
			tint->diffuseTexture = a_face->diffuseTexture;
			tint->normalTexture = a_face->normalTexture;
			tint->rimSoftLightingTexture = a_face->rimSoftLightingTexture;
			tint->specularBackLightingTexture = a_face->specularBackLightingTexture;
			tint->textureSet = a_face->textureSet;
			tint->materialAlpha = a_face->materialAlpha;
			tint->refractionPower = a_face->refractionPower;
			tint->specularPower = a_face->specularPower;
			tint->specularColorScale = a_face->specularColorScale;
			tint->subSurfaceLightRolloff = a_face->subSurfaceLightRolloff;
			tint->rimLightPower = a_face->rimLightPower;

			a_lsp->SetMaterial(tint, true);
			if (!a_lsp->material) {
				return false;
			}
			a_lsp->flags.reset(Flag::kFace);
			a_lsp->flags.set(Flag::kFaceGenRGBTint);
			a_lsp->DoClearRenderPasses();

			a_orig.swappedFace = true;
			a_orig.faceMaterial = saved;
			a_orig.ours = a_lsp->material;
			return true;
		}

		void RestoreFace(RE::BSLightingShaderProperty* a_lsp, const Original& a_orig)
		{
			if (!a_orig.faceMaterial) {
				return;
			}
			a_lsp->SetMaterial(a_orig.faceMaterial, true);
			a_lsp->flags.reset(Flag::kFaceGenRGBTint);
			a_lsp->flags.set(Flag::kFace);
			a_lsp->DoClearRenderPasses();
		}

		RE::NiColor NpcTint(RE::Actor* a_actor)
		{
			RE::NiColor c{ 1.0f, 1.0f, 1.0f };
			if (auto npc = a_actor->GetActorBase()) {
				c.red = npc->bodyTintColor.red / 255.0f;
				c.green = npc->bodyTintColor.green / 255.0f;
				c.blue = npc->bodyTintColor.blue / 255.0f;
			}
			return c;
		}

		// words in a mesh, node or texture name that mark a schlong / genital mesh
		bool GenitalWord(const std::string& a_text)
		{
			std::string word;
			auto check = [&]() {
				const bool hit = word.starts_with("schlong") || word.starts_with("genital") || word.starts_with("penis") ||
				                 word.starts_with("futa") || word == "sos" || word == "tng" || word == "sps" || word == "trx";
				word.clear();
				return hit;
			};
			for (unsigned char c : a_text) {
				if (std::isalnum(c)) {
					word.push_back(static_cast<char>(std::tolower(c)));
				} else if (!word.empty() && check()) {
					return true;
				}
			}
			return !word.empty() && check();
		}

		// NiOverride overlay shapes are named like "[Ovl3]", "[SOvl0]", "[FOvl1]", "[HnOvl2]", "[FtOvl0]"
		bool IsOverlay(RE::BSGeometry* a_geom)
		{
			const std::string_view name = a_geom->name.c_str() ? a_geom->name.c_str() : "";
			return name.starts_with('[') && name.find("Ovl") != std::string_view::npos;
		}

		bool OverlayTexture(MatBase* a_mat)
		{
			const char* p = nullptr;
			if (a_mat->diffuseTexture && !a_mat->diffuseTexture->name.empty() && !Tex::IsSlotTexture(a_mat->diffuseTexture.get())) {
				p = a_mat->diffuseTexture->name.c_str();
			} else if (a_mat->textureSet) {
				p = a_mat->textureSet->GetTexturePath(RE::BSTextureSet::Texture::kDiffuse);
			}
			if (!p) {
				return false;
			}
			std::string s(p);
			std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			std::ranges::replace(s, '/', '\\');
			return s.find("\\overlays\\") != std::string::npos || s.find("\\overlay\\") != std::string::npos ||
			       s.find("exmakeup") != std::string::npos || s.find("\\tattoos\\") != std::string::npos ||
			       s.find("slavetats") != std::string::npos;
		}

		bool IsGenital(RE::BSGeometry* a_geom, RE::BSLightingShaderProperty* a_lsp)
		{
			if (GenitalWord(a_geom->name.c_str())) {
				return true;
			}
			int depth = 0;
			for (auto node = a_geom->parent; node && depth < 3; node = node->parent, ++depth) {
				if (GenitalWord(node->name.c_str())) {
					return true;
				}
			}
			auto mat = static_cast<MatBase*>(a_lsp->material);
			if (mat->textureSet) {
				const char* p = mat->textureSet->GetTexturePath(RE::BSTextureSet::Texture::kDiffuse);
				if (p && GenitalWord(p)) {
					return true;
				}
			}
			return mat->diffuseTexture && GenitalWord(mat->diffuseTexture->name.c_str());
		}

		bool HasWord(const std::string& a_lower, std::initializer_list<const char*> a_words)
		{
			return std::ranges::any_of(a_words, [&](const char* a_w) { return a_lower.find(a_w) != std::string::npos; });
		}

		// hair, brows or beard: by the mesh name, its parent node and the texture
		int HairKindOf(RE::BSGeometry* a_geom, RE::BSLightingShaderProperty* a_lsp)
		{
			std::string text = a_geom->name.c_str() ? a_geom->name.c_str() : "";
			if (a_geom->parent && a_geom->parent->name.c_str()) {
				text += " ";
				text += a_geom->parent->name.c_str();
			}
			auto mat = static_cast<MatBase*>(a_lsp->material);
			if (mat->textureSet) {
				if (const char* p = mat->textureSet->GetTexturePath(RE::BSTextureSet::Texture::kDiffuse)) {
					text += " ";
					text += p;
				}
			}
			const auto lower = Lower(text);
			if (HasWord(lower, { "brow" })) {
				return kHairBrows;
			}
			if (HasWord(lower, { "beard", "facialhair", "facial hair", "mustache", "moustache", "goatee", "sideburn", "stubble" })) {
				return kHairBeard;
			}
			return kHairMain;
		}

		std::vector<Skin> FindSkins(RE::Actor* a_actor, const std::unordered_map<RE::BSLightingShaderProperty*, Original>& a_originals)
		{
			std::vector<RE::NiAVObject*> roots{ a_actor->Get3D(false) };
			if (a_actor == RE::PlayerCharacter::GetSingleton()) {
				roots.push_back(a_actor->Get3D(true));  // first person arms
			}

			std::vector<Skin> skins;
			for (auto root : roots) {
				Walk(root, [&](RE::NiAVObject* a_obj) {
					auto geom = a_obj->AsGeometry();
					if (!geom || IsOverlay(geom)) {
						return;  // RaceMenu / SlaveTats overlays (tattoos, makeup, blush ...) keep their own look
					}
					auto lsp = netimmerse_cast<RE::BSLightingShaderProperty*>(geom->GetGeometryRuntimeData().shaderProperty.get());
					if (!lsp || !lsp->material) {
						return;
					}
					if (OverlayTexture(static_cast<MatBase*>(lsp->material))) {
						return;  // overlays from other menus (Body Change NG, exmakeup ...): moles, freckles, paint
					}
					const auto feature = static_cast<MatBase*>(lsp->material)->GetFeature();
					auto it = a_originals.find(lsp);
					const bool ours = it != a_originals.end() && it->second.ours == lsp->material;
					const bool swappedFace = ours && it->second.swappedFace;
					if (feature == Feature::kFaceGen || swappedFace) {
						skins.push_back({ geom, lsp, false, false });
					} else if (feature == Feature::kHairTint) {
						skins.push_back({ geom, lsp, false, false, true, HairKindOf(geom, lsp) });
					} else if (IsGenital(geom, lsp)) {
						// any lit mesh: some schlongs use the skin shader, others a normal one
						if (static_cast<MatBase*>(lsp->material)->diffuseTexture) {
							skins.push_back({ geom, lsp, true, true });
						}
					} else if (feature == Feature::kFaceGenRGBTint) {
						skins.push_back({ geom, lsp, true, false });
					}
				});
			}
			// bodies first: the face is matched to the body. Hair last.
			std::ranges::stable_partition(skins, [](const Skin& a_s) { return a_s.isBody; });
			std::ranges::stable_partition(skins, [](const Skin& a_s) { return !a_s.isHair; });
			return skins;
		}

		void RestoreOne(std::unordered_map<RE::BSLightingShaderProperty*, Original>& a_originals, RE::BSLightingShaderProperty* a_lsp)
		{
			auto it = a_originals.find(a_lsp);
			if (it == a_originals.end()) {
				return;
			}
			if (it->second.swappedFace) {
				RestoreFace(a_lsp, it->second);
			} else {
				auto mat = static_cast<MatBase*>(a_lsp->material);
				DropTexture(mat, it->second);
				Write(mat, it->second, Values{}, false, true);
			}
			a_originals.erase(it);
		}

		// does this part get changed with these values?
		// hair part switched on in the settings (hair on, brows / beard following)
		bool HairOn(const Skin& a_skin, const Values& a_values)
		{
			if (!a_values.hair) {
				return false;
			}
			if (a_skin.hairKind == kHairBrows) {
				return a_values.browsFollow;
			}
			if (a_skin.hairKind == kHairBeard) {
				return a_values.beardFollow;
			}
			return true;
		}

		bool Wanted(const Skin& a_skin, const Values& a_values, int a_parts)
		{
			if (a_skin.isHair) {
				return HairOn(a_skin, a_values) && (a_parts & kHair) != 0;
			}
			if (a_skin.genital && !a_values.genitals) {
				return false;
			}
			return (a_parts & (a_skin.isBody ? kBody : kFace)) != 0;
		}

		// changes the game rebuilt away (new 3D, armor change): free their texture slots
		void Prune(std::unordered_map<RE::BSLightingShaderProperty*, Original>& a_originals, const std::vector<Skin>& a_skins)
		{
			for (auto it = a_originals.begin(); it != a_originals.end();) {
				const bool seen = std::ranges::any_of(a_skins, [&](const Skin& a_s) { return a_s.lsp == it->first; });
				const bool live = seen && it->first->material == it->second.ours;
				if (!live) {
					if (it->second.slot >= 0) {
						Tex::Release(it->second.slot, it->second.ours);
					}
					if (it->second.tintSlot >= 0) {
						Tex::Release(it->second.tintSlot, it->second.ours);
					}
					for (int m : it->second.mapSlot) {
						Tex::Release(m, it->second.ours);
					}
					it = a_originals.erase(it);
				} else {
					++it;
				}
			}
		}

		void ResetActor(RE::Actor* a_actor, int& a_body, int& a_face)
		{
			auto& originals = g_originals[a_actor->GetFormID()];
			auto skins = FindSkins(a_actor, originals);
			Prune(originals, skins);
			for (auto& s : skins) {
				auto it = originals.find(s.lsp);
				if (it == originals.end()) {
					continue;  // the game already shows the original skin here
				}
				if (it->second.swappedFace) {
					RestoreFace(s.lsp, it->second);
				} else {
					auto mat = static_cast<MatBase*>(s.lsp->material);
					DropTexture(mat, it->second);
					Write(mat, it->second, Values{}, false, true);
				}
				if (!s.isHair) {
					(s.isBody ? a_body : a_face)++;
				}
			}
			for (auto& [lsp, orig] : originals) {
				if (orig.slot >= 0) {
					Tex::Release(orig.slot, orig.ours);
				}
				if (orig.tintSlot >= 0) {
					Tex::Release(orig.tintSlot, orig.ours);
				}
				for (int m : orig.mapSlot) {
					Tex::Release(m, orig.ours);
				}
			}
			originals.clear();
			g_activeMode.erase(a_actor->GetFormID());
		}

		// ---------------------------------------------------------------- skin sets
		std::mutex g_setsLock;
		std::vector<SkinSet> g_sets;
		bool g_setsScanned{ false };

		std::vector<std::string> SplitRoots(const std::string& a_text)
		{
			std::vector<std::string> out;
			std::string cur;
			for (char c : a_text + ";") {
				if (c == ';') {
					while (!cur.empty() && (cur.back() == ' ' || cur.back() == '\\' || cur.back() == '/')) {
						cur.pop_back();
					}
					while (!cur.empty() && cur.front() == ' ') {
						cur.erase(0, 1);
					}
					if (!cur.empty()) {
						out.push_back(cur);
					}
					cur.clear();
				} else {
					cur += c == '/' ? '\\' : c;
				}
			}
			return out;
		}

		void ScanSets()
		{
			const auto roots = SplitRoots(CurrentSettings().skinRoots);
			std::vector<SkinSet> sets;
			std::set<std::string> seen;
			const std::filesystem::path data("Data");
			for (const auto& root : roots) {
				std::error_code ec;
				const auto base = data / root;
				if (!std::filesystem::is_directory(base, ec)) {
					continue;
				}
				std::filesystem::recursive_directory_iterator it(base, std::filesystem::directory_options::skip_permission_denied, ec), end;
				for (; !ec && it != end; it.increment(ec)) {
					if (it.depth() > 8) {
						it.disable_recursion_pending();
						continue;
					}
					if (!it->is_regular_file(ec)) {
						continue;
					}
					const auto file = Lower(it->path().filename().string());
					if (file != "femalebody_1.dds" && file != "malebody_1.dds" && file != "femalehead.dds" && file != "malehead.dds") {
						continue;
					}
					const auto dir = it->path().parent_path();
					// id = root + the part under it (a mod manager's virtual file system can report the real
					// folder, so the path is not taken relative to Data)
					const auto rel = dir.lexically_relative(base).string();
					if (rel.empty() || rel.starts_with("..")) {
						continue;
					}
					auto id = root + "\\" + rel;
					if (!seen.insert(Lower(id)).second) {
						continue;
					}
					// name: the folder under the root, plus the last folder (female, male, new, old ...)
					std::string name = rel;
					if (const auto pos = Lower(rel).find("\\textures\\"); pos != std::string::npos) {
						name = rel.substr(0, pos) + "  [" + dir.filename().string() + "]";
					}
					sets.push_back({ id, name });
				}
			}
			std::ranges::sort(sets, [](const SkinSet& a, const SkinSet& b) { return Lower(a.name) < Lower(b.name); });
			logger::info("Skin sets: {} found under {}", sets.size(), CurrentSettings().skinRoots);
			std::lock_guard lock(g_setsLock);
			g_sets = std::move(sets);
			g_setsScanned = true;
		}

		// the set's file for an original texture ("" if the set has none)
		std::string SetPath(const std::string& a_set, const std::string& a_orig)
		{
			if (a_set.empty() || a_set == "-" || a_orig.empty()) {
				return {};
			}
			const auto slash = a_orig.find_last_of('\\');
			const auto file = slash == std::string::npos ? a_orig : a_orig.substr(slash + 1);
			if (auto p = a_set + "\\" + file; Tex::LooseFileExists(p)) {
				return p;
			}
			// the set's own copy of the original path ("<set>\textures\actors\character\...")
			if (const auto pos = Lower(a_set).find("\\textures\\"); pos != std::string::npos) {
				if (auto p = a_set.substr(0, pos) + "\\" + a_orig; Tex::LooseFileExists(p)) {
					return p;
				}
			}
			return {};
		}

		// a follower / NPC with its own skin (its own skin armor, or textures outside the usual folders)
		bool CustomSkinActor(RE::Actor* a_actor)
		{
			if (!a_actor || a_actor->IsPlayerRef()) {
				return false;
			}
			auto npc = a_actor->GetActorBase();
			auto race = a_actor->GetRace();
			return npc && npc->skin && (!race || npc->skin != race->skin);
		}

		bool StandardTexture(const std::string& a_path)
		{
			const auto p = Lower(a_path);
			// Body Change NG makes its own head per skin in its cache: a normal head, not a custom follower skin
			return p.starts_with("textures\\actors\\character\\") || p.find("\\bodychangeng\\cache\\") != std::string::npos;
		}

		// the head's colour texture (not makeup, detail or the like)
		bool IsHeadTexture(const std::string& a_path)
		{
			const auto p = Lower(a_path);
			const auto slash = p.find_last_of('\\');
			const auto file = slash == std::string::npos ? p : p.substr(slash + 1);
			return file.find("head") != std::string::npos && file.find("detail") == std::string::npos && file.find("_msn") == std::string::npos &&
			       file.find("_n.") == std::string::npos && file.find("_s.") == std::string::npos && file.find("_sk.") == std::string::npos;
		}

		// ---------------------------------------------------------------- neck seam from the meshes
		struct Vtx
		{
			float x, y, z, u, v;
		};

		float Half(std::uint16_t a_h)
		{
			const std::uint32_t sign = (a_h >> 15) & 1;
			const std::uint32_t exp = (a_h >> 10) & 0x1F;
			const std::uint32_t man = a_h & 0x3FF;
			float f;
			if (exp == 0) {
				f = std::ldexp(static_cast<float>(man), -24);
			} else if (exp == 31) {
				f = 0.0f;  // inf / nan: not a real position or uv
			} else {
				f = std::ldexp(static_cast<float>(man | 0x400), static_cast<int>(exp) - 25);
			}
			return sign ? -f : f;
		}

		// positions and uvs of a skinned mesh, from the copy the game keeps in memory
		std::vector<Vtx> ReadVerts(RE::BSGeometry* a_geom)
		{
			std::vector<Vtx> out;
			if (!a_geom) {
				return out;
			}
			auto& rd = a_geom->GetGeometryRuntimeData();
			auto skin = rd.skinInstance.get();
			auto part = skin ? skin->skinPartition.get() : nullptr;
			if (!part || part->numPartitions == 0 || !part->partitions.data()) {
				return out;
			}
			auto& p0 = part->partitions[0];
			auto buf = p0.buffData;
			if (!buf || !buf->rawVertexData) {
				return out;
			}
			RE::BSGraphics::VertexDesc desc = p0.vertexDesc;
			const auto flags = desc.GetFlags();
			if (!(flags & RE::BSGraphics::Vertex::VF_UV)) {
				return out;
			}
			const std::uint32_t stride = desc.GetSize();
			const std::uint32_t count = part->vertexCount;
			if (stride < 4 || stride > 128 || count == 0 || count > 200000) {
				return out;
			}
			const std::uint32_t uvOff = desc.GetAttributeOffset(RE::BSGraphics::Vertex::VA_TEXCOORD0);
			const bool hasPos = (flags & RE::BSGraphics::Vertex::VF_VERTEX) != 0;
			const bool full = (flags & RE::BSGraphics::Vertex::VF_FULLPREC) != 0;
			const std::uint32_t posOff = desc.GetAttributeOffset(RE::BSGraphics::Vertex::VA_POSITION);

			// a FaceGen head keeps its (morphed) positions apart
			const float* dyn = nullptr;
			std::uint32_t dynCount = 0;
			if (!hasPos) {
				auto d = netimmerse_cast<RE::BSDynamicTriShape*>(a_geom);
				if (!d) {
					return out;
				}
				auto& dd = d->GetDynamicTrishapeRuntimeData();
				dyn = static_cast<const float*>(dd.dynamicData);
				dynCount = dd.dataSize / 16;
				if (!dyn || dynCount < count) {
					return out;
				}
			}
			out.reserve(count);
			const std::uint8_t* base = buf->rawVertexData;
			for (std::uint32_t i = 0; i < count; ++i) {
				const std::uint8_t* v = base + static_cast<std::size_t>(i) * stride;
				Vtx o{};
				if (hasPos) {
					if (full) {
						const float* f = reinterpret_cast<const float*>(v + posOff);
						o.x = f[0], o.y = f[1], o.z = f[2];
					} else {
						const std::uint16_t* h = reinterpret_cast<const std::uint16_t*>(v + posOff);
						o.x = Half(h[0]), o.y = Half(h[1]), o.z = Half(h[2]);
					}
				} else {
					o.x = dyn[4 * i], o.y = dyn[4 * i + 1], o.z = dyn[4 * i + 2];
				}
				const std::uint16_t* uv = reinterpret_cast<const std::uint16_t*>(v + uvOff);
				o.u = Half(uv[0]);
				o.v = Half(uv[1]);
				o.u -= std::floor(o.u);
				o.v -= std::floor(o.v);
				if (!std::isfinite(o.x) || !std::isfinite(o.y) || !std::isfinite(o.z)) {
					continue;
				}
				out.push_back(o);
			}
			return out;
		}

		// seam points: head vertices at the bottom of the head that sit on a body vertex.
		// head u, v, body u, v for each point
		struct SeamCache
		{
			RE::BSGeometry* head{ nullptr };
			RE::BSGeometry* body{ nullptr };
			std::size_t headCount{ 0 };
			std::size_t bodyCount{ 0 };
			std::vector<float> pairs;
		};
		std::map<RE::FormID, SeamCache> g_seams;

		std::vector<float> SeamPairs(RE::FormID a_id, RE::BSGeometry* a_head, RE::BSGeometry* a_body)
		{
			const auto head = ReadVerts(a_head);
			const auto body = ReadVerts(a_body);
			auto& cache = g_seams[a_id];
			if (cache.head == a_head && cache.body == a_body && cache.headCount == head.size() && cache.bodyCount == body.size()) {
				return cache.pairs;
			}
			cache = { a_head, a_body, head.size(), body.size(), {} };
			if (head.size() < 50 || body.size() < 50) {
				logger::info("Neck seam: could not read the meshes (head {} / body {} points)", head.size(), body.size());
				return {};
			}
			float zmin = 1e9f, zmax = -1e9f;
			for (auto& h : head) {
				zmin = std::min(zmin, h.z);
				zmax = std::max(zmax, h.z);
			}
			const float band = zmin + (zmax - zmin) * 0.3f;
			std::vector<const Vtx*> bodyNear;
			for (auto& b : body) {
				if (b.z > zmin - 3.0f && b.z < band + 3.0f) {
					bodyNear.push_back(&b);
				}
			}
			struct Hit
			{
				const Vtx* h;
				const Vtx* b;
				float d;
			};
			std::vector<Hit> hits;
			for (auto& h : head) {
				if (h.z > band) {
					continue;
				}
				const Vtx* best = nullptr;
				float bd = 1e9f;
				for (auto b : bodyNear) {
					const float dx = h.x - b->x, dy = h.y - b->y, dz = h.z - b->z;
					const float d = dx * dx + dy * dy + dz * dz;
					if (d < bd) {
						bd = d;
						best = b;
					}
				}
				if (best) {
					hits.push_back({ &h, best, std::sqrt(bd) });
				}
			}
			std::vector<float> pairs;
			for (float limit : { 0.3f, 1.0f, 2.5f }) {
				pairs.clear();
				for (auto& x : hits) {
					if (x.d <= limit) {
						pairs.insert(pairs.end(), { x.h->u, x.h->v, x.b->u, x.b->v });
					}
				}
				if (pairs.size() / 4 >= 12) {
					break;
				}
			}
			if (pairs.size() / 4 < 12) {
				logger::info("Neck seam: head and body do not meet in the meshes (closest {} points)", pairs.size() / 4);
				pairs.clear();
			} else if (pairs.size() / 4 > 800) {  // enough to measure and blend
				std::vector<float> thin;
				const std::size_t step = pairs.size() / 4 / 800 + 1;
				for (std::size_t k = 0; k < pairs.size() / 4; k += step) {
					thin.insert(thin.end(), pairs.begin() + 4 * k, pairs.begin() + 4 * k + 4);
				}
				pairs = std::move(thin);
			}
			if (!pairs.empty()) {
				logger::info("Neck seam: {} seam points between head and body", pairs.size() / 4);
			}
			cache.pairs = pairs;
			return pairs;
		}

		void RunShader(RE::Actor* a_actor, const Values& a_values, int a_parts)
		{
			const auto who = NameOf(a_actor);
			auto& originals = g_originals[a_actor->GetFormID()];
			auto skins = FindSkins(a_actor, originals);
			Prune(originals, skins);

			// the body's original tint is what the face gets as well.
			// Keep the PROPERTY, not its material: the body loop below puts our copy on it with
			// SetMaterial, and the engine frees the old material when nothing else uses it
			// (always the case after a reset or a mode switch: then it is our earlier copy).
			// A material pointer kept from here would point to freed memory (CTD in Create()).
			RE::BSLightingShaderProperty* templateLsp = nullptr;
			std::optional<RE::NiColor> bodyTint;
			for (auto& s : skins) {
				if (!s.isBody || s.genital || static_cast<MatBase*>(s.lsp->material)->GetFeature() != Feature::kFaceGenRGBTint) {
					continue;
				}
				templateLsp = s.lsp;
				auto it = originals.find(s.lsp);
				bodyTint = it != originals.end() ? it->second.tint : static_cast<MatTint*>(s.lsp->material)->tintColor;
				break;
			}
			// the material the template property shows right now (ours after the body loop)
			auto bodyTemplate = [&]() -> MatTint* {
				if (!templateLsp || !templateLsp->material) {
					return nullptr;
				}
				auto mat = static_cast<MatBase*>(templateLsp->material);
				return mat->GetFeature() == Feature::kFaceGenRGBTint ? static_cast<MatTint*>(mat) : nullptr;
			};
			const RE::NiColor faceTint = bodyTint ? *bodyTint : NpcTint(a_actor);

			int body = 0;
			int face = 0;
			int faceTinted = 0;
			int hair = 0;
			const Values hairValues = HairView(a_values);
			for (auto& s : skins) {
				if (s.isHair) {
					if (!HairOn(s, a_values)) {
						RestoreOne(originals, s.lsp);  // hair off, or brows / beard stopped following
						continue;
					}
					if (!Wanted(s, a_values, a_parts)) {
						continue;
					}
					auto it = originals.find(s.lsp);
					if (it == originals.end()) {
						auto mat = static_cast<MatBase*>(s.lsp->material);
						Original orig = Capture(mat, true, *TintOf(mat));
						orig.ours = PutCopy(s.lsp, mat);
						if (!orig.ours) {
							continue;
						}
						it = originals.insert_or_assign(s.lsp, orig).first;
					}
					Values hv = hairValues;
					if (hv.exactColor) {
						// shader mode cannot measure the texture: a typical hair texture averages about half
						// brightness, so the hair colour (tint) is about twice the wanted colour
						constexpr float kHairTexture = 0.5f;
						const float orig[3]{ it->second.tint.red, it->second.tint.green, it->second.tint.blue };
						hv.tone = 1.0f;
						for (int c = 0; c < 3; ++c) {
							hv.color[c] = Clamp(hv.target[c] / kHairTexture / std::max(orig[c], 0.02f), 0.0f, 20.0f);
						}
					}
					Write(static_cast<MatBase*>(s.lsp->material), it->second, hv, false, true, who.c_str());
					hair++;
					continue;
				}
				if (s.genital && !a_values.genitals) {
					RestoreOne(originals, s.lsp);  // was changed before the tick went off
					continue;
				}
				if (!Wanted(s, a_values, a_parts)) {
					continue;
				}
				auto lsp = s.lsp;
				auto mat = static_cast<MatBase*>(lsp->material);
				auto it = originals.find(lsp);

				if (!s.isBody) {
					// face follows the body, or stops following it
					if (it != originals.end() && it->second.swappedFace && !a_values.faceFollows) {
						RestoreFace(lsp, it->second);
						originals.erase(it);
						it = originals.end();
						mat = static_cast<MatBase*>(lsp->material);
					}
					if (it == originals.end()) {
						Original orig = Capture(mat, true, faceTint);
						auto tmpl = a_values.faceFollows ? bodyTemplate() : nullptr;
						if (tmpl) {
							if (!SwapFaceToTint(lsp, mat, tmpl, orig)) {
								continue;
							}
						} else {
							orig.hasTint = false;
							orig.ours = PutCopy(lsp, mat);
							if (!orig.ours) {
								continue;
							}
						}
						it = originals.insert_or_assign(lsp, orig).first;
					}
					Write(static_cast<MatBase*>(lsp->material), it->second, HeadView(a_values), true, true, who.c_str());
					face++;
					if (it->second.swappedFace) {
						faceTinted++;
					}
					continue;
				}

				if (it == originals.end()) {
					const bool tinted = mat->GetFeature() == Feature::kFaceGenRGBTint;
					Original orig = Capture(mat, tinted, tinted ? static_cast<MatTint*>(mat)->tintColor : RE::NiColor{ 1.0f, 1.0f, 1.0f });
					orig.ours = PutCopy(lsp, mat);
					if (!orig.ours) {
						continue;
					}
					it = originals.insert_or_assign(lsp, orig).first;
				}
				Write(static_cast<MatBase*>(lsp->material), it->second, a_values, false, true, who.c_str());
				body++;
			}

			const auto name = NameOf(a_actor);
			const auto hairText = hair > 0 ? std::format(", {} hair parts", hair) : std::string{};
			if (body == 0 && face == 0 && hair == 0) {
				SetStatus(std::format("{}: nothing found that this can change (custom shader, or not loaded).", name));
			} else if (a_values.faceFollows && faceTinted == 0 && face > 0) {
				SetStatus(std::format("{}: {} body parts{} changed. The face could not follow (no body skin found to copy from).", name, body, hairText));
			} else {
				SetStatus(std::format("{}: {} body parts, {} face parts{} changed{}.", name, body, face, hairText,
					faceTinted > 0 ? " (face uses the body colour)" : ""));
			}
		}

		void RunTexture(RE::Actor* a_actor, const Values& a_values, int a_parts)
		{
			const auto who = NameOf(a_actor);
			auto& originals = g_originals[a_actor->GetFormID()];
			// overlays changed by an older version: give them their own look back
			{
				std::vector<RE::BSLightingShaderProperty*> overlays;
				for (auto& [lsp, orig] : originals) {
					if (orig.ours && lsp->material == orig.ours && OverlayTexture(static_cast<MatBase*>(orig.ours))) {
						overlays.push_back(lsp);
					}
				}
				for (auto lsp : overlays) {
					RestoreOne(originals, lsp);
				}
				if (!overlays.empty()) {
					logger::info("{}: {} overlay part(s) (moles, freckles, paint ...) given their own look back", who, overlays.size());
				}
			}
			auto skins = FindSkins(a_actor, originals);
			Prune(originals, skins);

			// recolour settings from a skin / head / hair set of values
			auto makeParams = [](const Values& a_v) {
				Tex::Params p;
				p.tone = a_v.tone;
				p.contrast = a_v.contrast;
				p.saturation = a_v.saturation;
				std::copy_n(a_v.color, 3, p.color);
				p.opacity = a_v.opacity;
				p.detail = a_v.detail;
				p.detailSize = a_v.detailSize;
				if (a_v.exactColor) {
					// the texture is measured and its average becomes the picked colour; tone and colour
					// sliders are not used then (the face fine-tune still is)
					p.exact = true;
					std::copy_n(a_v.target, 3, p.target);
					p.tone = 1.0f;
					std::fill_n(p.color, 3, 1.0f);
				}
				return p;
			};
			Tex::Params bodyParams = makeParams(a_values);
			const Values headValues = HeadView(a_values);

			const Values hairValues = HairView(a_values);
			Tex::Params hairParams = makeParams(hairValues);
			hairParams.hairShader = true;
			if (hairValues.exactColor) {
				// hair textures are often very dark or black (the strands are in the alpha): dye them,
				// and the hair colour (tint) is set to neutral below so the shader shows the dye as it is
				hairParams.exact = false;
				hairParams.dye = true;
				std::copy_n(hairValues.target, 3, hairParams.target);
			}

			Tex::Params faceParams = makeParams(headValues);
			faceParams.tone *= a_values.faceTone;
			for (int c = 0; c < 3; ++c) {
				faceParams.color[c] *= a_values.faceColor[c];
			}
			const Settings settings = CurrentSettings();
			// screen calibration (experimental): exact colours as they really show on screen, after light and
			// post-processing. A multiplier on top of the exact colour, found with "Calibrate on screen".
			if (settings.expScreenExact) {
				if (a_values.exactColor) {
					for (int c = 0; c < 3; ++c) {
						bodyParams.after[c] = Clamp(a_values.screenSkin[c], 0.25f, 4.0f);
						if (!a_values.headIndependent) {
							faceParams.after[c] *= bodyParams.after[c];  // the head follows the skin
						}
					}
				}
				if (hairParams.dye) {
					for (int c = 0; c < 3; ++c) {
						hairParams.target[c] = std::clamp(hairParams.target[c] * Clamp(a_values.screenHair[c], 0.25f, 4.0f), 0.0f, 1.0f);
					}
				}
			}
			const bool customSkin = CustomSkinActor(a_actor);
			// skin source: the file a part is recoloured from (the original, or the skin set's copy of it)
			auto setFor = [&](bool a_head) -> std::string {
				if (a_head && a_values.headIndependent && a_values.headSet[0]) {
					return a_values.headSet;  // "-" = as it is
				}
				return a_values.skinSet;
			};
			auto mapSource = [&](const std::string& a_path, bool a_head) -> std::string {
				if (a_head && a_values.headFile[0] && a_path.empty() == false && IsHeadTexture(a_path)) {
					return a_values.headFile;  // the head texture the user picked by path
				}
				const auto set = setFor(a_head);
				if (set.empty() || set == "-" || a_path.empty()) {
					return a_path;
				}
				if (!settings.winCustomSkins && (customSkin || !StandardTexture(a_path))) {
					return a_path;  // custom follower skin: kept, only recoloured
				}
				auto p = SetPath(set, a_path);
				return p.empty() ? a_path : p;
			};

			// the body texture the face is matched to: the main body, not hands or feet.
			// Found first, so "Apply face" alone still matches the face to the body.
			Tex::Match match;
			int bestScore = -1;
			const Skin* mainBody = nullptr;
			for (auto& s : skins) {
				if (!s.isBody || s.genital) {
					continue;
				}
				auto mat = static_cast<MatBase*>(s.lsp->material);
				std::string path;
				RE::NiColor tint;
				if (auto it = originals.find(s.lsp); it != originals.end()) {
					path = it->second.diffusePath;
					tint = it->second.tint;
				} else {
					path = DiffusePath(mat, mat->diffuseTexture.get());
					tint = mat->GetFeature() == Feature::kFaceGenRGBTint ? static_cast<MatTint*>(mat)->tintColor : NpcTint(a_actor);
				}
				if (path.empty()) {
					continue;
				}
				const auto lower = Lower(path);
				const int score = lower.contains("hand") || lower.contains("feet") || lower.contains("foot") ? 0 :
				                  lower.contains("body")                                                      ? 2 :
				                                                                                                1;
				if (score > bestScore) {
					bestScore = score;
					mainBody = &s;
					match.bodyPath = mapSource(path, false);
					match.bodyParams = bodyParams;
					match.bodyTint[0] = tint.red;
					match.bodyTint[1] = tint.green;
					match.bodyTint[2] = tint.blue;
					if (bodyParams.exact) {
						std::copy_n(match.bodyTint, 3, match.bodyParams.shaderTint);
					}
				}
			}

			// ---- neck seam: the head (FaceGen part) and the main body meet at the neck
			const Skin* headSkin = nullptr;
			for (auto& s : skins) {
				if (s.isBody || s.isHair || s.genital) {
					continue;
				}
				if (!headSkin || static_cast<MatBase*>(s.lsp->material)->GetFeature() == Feature::kFaceGen) {
					headSkin = &s;
				}
			}
			// how the head should change to look like the body at the seam (manual part)
			Tex::Seam seamBase;
			float seamMult[3];
			float seamSat;
			{
				const float tone = Clamp(a_values.neckTone, 0.25f, 4.0f);
				const float warm = Clamp(a_values.neckWarmth, -1.0f, 1.0f) * 0.08f;
				const float strength = Clamp(a_values.seamStrength, 0.0f, 1.0f);
				const float w[3]{ 1.0f + warm, 1.0f, 1.0f - warm };
				for (int c = 0; c < 3; ++c) {
					const float m = tone * w[c] * Clamp(a_values.seamColor[c], 0.25f, 4.0f);
					seamMult[c] = 1.0f + (m - 1.0f) * strength;
				}
				seamSat = 1.0f + (Clamp(a_values.seamSaturation, 0.0f, 2.5f) - 1.0f) * strength;
				std::copy_n(seamMult, 3, seamBase.mult);
				seamBase.saturation = seamSat;
				seamBase.width = Clamp(a_values.neckHeight, 0.02f, 0.6f);
			}
			const bool wholeHead = a_values.seamScope == 0;
			if (wholeHead) {
				// whole head: a plain colour change of the head texture
				// after the face match, so the match does not undo it
				for (int c = 0; c < 3; ++c) {
					faceParams.after[c] *= seamMult[c];
				}
				faceParams.afterSaturation = seamSat;
			}
			const bool autoNeck = settings.expAutoNeck && a_values.neckAuto && !wholeHead;
			const float share = a_values.neckHead && a_values.neckBody ? 0.5f : a_values.neckHead ? 1.0f : 0.0f;
			std::vector<float> pairs;
			if (!wholeHead && (settings.expMeshSeam || autoNeck) && headSkin && mainBody && (a_values.neckHead || a_values.neckBody)) {
				pairs = SeamPairs(a_actor->GetFormID(), headSkin->geom, mainBody->geom);
			}
			if (autoNeck && !pairs.empty() && bestScore >= 0) {
				seamBase.autoOn = true;
				seamBase.pairs = pairs;
				seamBase.bodyPath = match.bodyPath;
				seamBase.bodyParams = match.bodyParams;
				std::copy_n(match.bodyTint, 3, seamBase.bodyTint);
				// the head as the head part will be made below
				auto hmat = static_cast<MatBase*>(headSkin->lsp->material);
				std::string hpath, htint;
				RE::NiColor htc = NpcTint(a_actor);
				if (auto it = originals.find(headSkin->lsp); it != originals.end()) {
					hpath = it->second.diffusePath;
					htint = it->second.faceTintPath;
					htc = it->second.tint;
				} else {
					hpath = DiffusePath(hmat, hmat->diffuseTexture.get());
					htint = FaceTintPath(hmat);
					if (auto t = TintOf(hmat)) {
						htc = *t;
					}
				}
				seamBase.headPath = mapSource(hpath, true);
				seamBase.headParams = faceParams;
				if (faceParams.exact) {
					seamBase.headParams.shaderTint[0] = htc.red;
					seamBase.headParams.shaderTint[1] = htc.green;
					seamBase.headParams.shaderTint[2] = htc.blue;
				}
				if (a_values.autoMatch && !a_values.headIndependent) {
					seamBase.headMatch = match;
					seamBase.headMatch.on = true;
					seamBase.headMatch.strength = a_values.matchStrength;
					seamBase.headMatch.faceTintPath = htint;
					std::copy_n(match.bodyTint, 3, seamBase.headMatch.faceTintFallback);
				}
				seamBase.headTintPath = htint;
				std::copy_n(match.bodyTint, 3, seamBase.headTintFallback);
			}
			auto seamFor = [&](const Skin& a_s) -> Tex::Seam {
				Tex::Seam seam;
				if (wholeHead) {
					return seam;
				}
				if (&a_s == headSkin && a_values.neckHead) {
					seam = seamBase;
					seam.exponent = share;
					seam.fromBottom = true;
					if (settings.expMeshSeam) {
						for (std::size_t k = 0; k + 3 < pairs.size(); k += 4) {
							seam.uv.insert(seam.uv.end(), { pairs[k], pairs[k + 1] });
						}
					}
				} else if (&a_s == mainBody && a_values.neckBody) {
					seam = seamBase;
					seam.exponent = share - 1.0f;
					seam.fromBottom = false;
					if (settings.expMeshSeam) {
						for (std::size_t k = 0; k + 3 < pairs.size(); k += 4) {
							seam.uv.insert(seam.uv.end(), { pairs[k + 2], pairs[k + 3] });
						}
					}
				}
				if (std::fabs(seam.exponent) < 0.001f) {
					return {};
				}
				return seam;
			};

			int body = 0;
			int face = 0;
			int hair = 0;
			int failed = 0;
			int yielded = 0;
			int fromSet = 0;
			for (auto& s : skins) {
				if (s.isHair && !HairOn(s, a_values)) {
					RestoreOne(originals, s.lsp);  // hair off, or brows / beard stopped following
					continue;
				}
				if (s.genital && !a_values.genitals) {
					RestoreOne(originals, s.lsp);  // was changed before the tick went off
					continue;
				}
				if (!Wanted(s, a_values, a_parts)) {
					continue;
				}
				auto lsp = s.lsp;
				auto mat = static_cast<MatBase*>(lsp->material);
				auto it = originals.find(lsp);
				if (it == originals.end()) {
					auto tintPtr = TintOf(mat);
					Original orig = Capture(mat, tintPtr != nullptr, tintPtr ? *tintPtr : NpcTint(a_actor));
					orig.ours = PutCopy(lsp, mat);
					if (!orig.ours) {
						continue;
					}
					auto copy = static_cast<MatBase*>(orig.ours);
					orig.origDiffuse = copy->diffuseTexture;
					orig.diffusePath = DiffusePath(copy, copy->diffuseTexture.get());
					if (copy->GetFeature() == Feature::kFaceGen) {
						orig.origFaceTint = static_cast<RE::BSLightingShaderMaterialFacegen*>(copy)->tintTexture;
						orig.faceTintPath = FaceTintPath(copy);
					}
					it = originals.insert_or_assign(lsp, orig).first;
				}
				auto& orig = it->second;
				mat = static_cast<MatBase*>(lsp->material);
				// light values; the colour goes into the texture
				if (s.isHair && hairValues.exactColor) {
					// dyed hair: neutral hair colour (tint), so the dye shows as picked
					Values neutral = hairValues;
					neutral.tone = 1.0f;
					neutral.opacity = 1.0f;
					const float t[3]{ orig.tint.red, orig.tint.green, orig.tint.blue };
					for (int c = 0; c < 3; ++c) {
						neutral.color[c] = 1.0f / std::max(t[c], 0.02f);
					}
					Write(mat, orig, neutral, false, true, who.c_str());
				} else {
					Write(mat, orig, s.isHair ? hairValues : s.isBody ? a_values : headValues, !s.isBody && !s.isHair, false, who.c_str());
				}

				// another mod (skin swap, transformation, NiOverride) put its own texture on our material:
				// recolour that one from now on
				if (auto now = mat->diffuseTexture.get(); now && now != orig.origDiffuse.get() && !Tex::IsSlotTexture(now)) {
					const auto path = DiffusePath(mat, now);
					if (!settings.winTextureMods && !s.isHair) {
						// the other mod wins: its texture stays, with the original light values, until you apply again
						if (!orig.yielded) {
							logger::info("Compatibility: another mod changed the skin texture of {} to {} - leaving that part to it", who, path);
						}
						if (orig.slot >= 0) {
							Tex::Release(orig.slot, orig.ours);
							orig.slot = -1;
						}
						DropMaps(mat, orig);
						orig.requested = false;
						orig.yielded = true;
						Write(mat, orig, Values{}, false, true, who.c_str());
						yielded++;
						continue;
					}
					logger::info("Compatibility: another mod changed the skin texture of {} to {} - recolouring that one", who, path);
					orig.origDiffuse.reset(now);
					orig.diffusePath = path;
					orig.requested = false;
				}
				orig.yielded = false;

				if (orig.diffusePath.empty()) {
					failed++;
					continue;
				}

				Tex::Match faceMatch;
				if (!s.isBody && !s.isHair && a_values.autoMatch && !a_values.headIndependent && bestScore >= 0) {
					faceMatch = match;
					faceMatch.on = true;
					faceMatch.strength = a_values.matchStrength;
					faceMatch.faceTintPath = orig.faceTintPath;
					std::copy_n(match.bodyTint, 3, faceMatch.faceTintFallback);
				}

				// makeup: the FaceGen tint texture (NPCs only: the player's is made in game)
				if (!s.isBody && mat->GetFeature() == Feature::kFaceGen) {
					Tex::Params tintParams = faceParams;
					tintParams.tone = 1.0f;  // keep the makeup's own brightness, shift only its colour
					tintParams.contrast = 1.0f;
					const bool makeup = a_values.recolorMakeup && !orig.faceTintPath.empty();
					if (makeup) {
						faceMatch.tintRecolored = faceMatch.on;
						faceMatch.tintParams = tintParams;
						if (!orig.tintRequested || !(orig.lastTintParams == tintParams)) {
							if (Tex::Request(lsp, orig.ours, orig.faceTintPath, tintParams, Tex::Match{}, orig.tintSlot, Tex::kFaceTintTex)) {
								orig.tintRequested = true;
								orig.lastTintParams = tintParams;
							}
						}
					} else {
						DropFaceTint(mat, orig);
					}
				}

				auto params = s.isHair ? hairParams : s.isBody ? bodyParams : faceParams;
				if (params.exact) {
					// aim at what the skin shader draws with this part's skin tint, not at the bare texture
					params.shaderTint[0] = orig.tint.red;
					params.shaderTint[1] = orig.tint.green;
					params.shaderTint[2] = orig.tint.blue;
				}
				const std::string source = s.isHair ? orig.diffusePath : mapSource(orig.diffusePath, !s.isBody);
				const bool usesSet = source != orig.diffusePath;
				if (usesSet) {
					fromSet++;
				}
				// skin set maps (experimental): normal, soft lighting / subsurface, specular, face detail
				CaptureMaps(mat, orig);
				for (int i = 0; i < Original::kMaps; ++i) {
					auto field = MapField(mat, i);
					std::string want;
					if (field && usesSet && settings.expFullSet && orig.origMap[i] && !orig.origMap[i]->name.empty()) {
						want = SetPath(setFor(!s.isBody), Tex::NormalizePath(orig.origMap[i]->name.c_str()));
					}
					if (want == orig.mapSource[i]) {
						continue;
					}
					if (want.empty()) {
						if (field) {
							*field = orig.origMap[i];
						}
						Tex::Release(orig.mapSlot[i], orig.ours);
						orig.mapSlot[i] = -1;
						orig.mapSource[i].clear();
						continue;
					}
					Tex::Params copy;
					copy.copy = true;
					if (Tex::Request(lsp, orig.ours, want, copy, Tex::Match{}, orig.mapSlot[i], Tex::kNormal + i)) {
						orig.mapSource[i] = want;
					}
				}
				const Tex::Seam seam = s.isHair ? Tex::Seam{} : seamFor(s);
				if (!orig.requested || !(orig.lastParams == params) || !(orig.lastMatch == faceMatch) || orig.lastSource != source || !(orig.lastSeam == seam)) {
					if (Tex::Request(lsp, orig.ours, source, params, faceMatch, orig.slot, Tex::kDiffuse, seam)) {
						orig.requested = true;
						orig.lastParams = params;
						orig.lastMatch = faceMatch;
						orig.lastSource = source;
						orig.lastSeam = seam;
					} else {
						failed++;
						continue;
					}
				}
				(s.isHair ? hair : s.isBody ? body : face)++;
			}

			const auto name = NameOf(a_actor);
			if (body == 0 && face == 0 && hair == 0) {
				SetStatus(std::format("{}: no texture could be changed. {}", name, Tex::LastError()));
			} else {
				// the head gets exactly the body's light (subsurface, rim, gloss, shine): light differences show as a seam too
				if (a_values.headLightFromBody && headSkin && mainBody) {
					auto bm = static_cast<MatBase*>(mainBody->lsp->material);
					auto hm = static_cast<MatBase*>(headSkin->lsp->material);
					auto hit = originals.find(headSkin->lsp);
					if (bm && hm && hit != originals.end() && hm == hit->second.ours) {
						hm->subSurfaceLightRolloff = bm->subSurfaceLightRolloff;
						hm->rimLightPower = bm->rimLightPower;
						hm->specularColorScale = bm->specularColorScale * Clamp(a_values.headGloss, 0.0f, 3.0f);
						hm->specularPower = bm->specularPower;
						hm->specularColor = bm->specularColor;
						auto& ho = hit->second;
						ho.lastRolloff = hm->subSurfaceLightRolloff;
						ho.lastRim = hm->rimLightPower;
						ho.lastSpecScale = hm->specularColorScale;
						ho.lastPower = hm->specularPower;
						ho.lastSpecColor = hm->specularColor;
						logger::info("{}: head light = body light (subsurface {:.2f}, rim {:.2f}, gloss {:.2f}, shine {:.1f})", name,
							hm->subSurfaceLightRolloff, hm->rimLightPower, hm->specularColorScale, hm->specularPower);
					}
				}
				SetStatus(std::format("{}: texture mode on {} body parts, {} face parts and {} hair parts{}{}{}{}.", name, body, face, hair,
					failed > 0 ? std::format(", {} skipped", failed) : std::string{},
					face > 0 && a_values.autoMatch && bestScore >= 0 ? ", face matched to body" : "",
					fromSet > 0 ? std::format(", {} from the skin set", fromSet) : std::string{},
					yielded > 0 ? std::format(", {} left to another mod", yielded) : std::string{}));
			}
		}

		// a_reset: put everything back as it was
		void Run(RE::Actor* a_actor, const Values& a_in, bool a_reset, int a_parts)
		{
			const auto id = a_actor->GetFormID();
			Values a_values = a_in;
			if (!CurrentSettings().expShaderMode) {
				a_values.mode = kTextureMode;  // shader mode is switched off (experimental, Troubleshoot tab)
			}
			if (a_reset) {
				int body = 0;
				int face = 0;
				ResetActor(a_actor, body, face);
				SetStatus(std::format("{}: original skin back ({} body parts, {} face parts).", NameOf(a_actor), body, face));
				return;
			}

			const int switchedOn = (a_values.body ? kBody : 0) | (a_values.face ? kFace : 0) | (a_values.hair ? kHair : 0);
			int parts = a_parts == 0 ? switchedOn : a_parts;

			// switching mode: start from the original skin, then do every switched-on part again
			if (auto it = g_activeMode.find(id); it != g_activeMode.end() && it->second != a_values.mode) {
				int body = 0;
				int face = 0;
				ResetActor(a_actor, body, face);
				parts |= switchedOn;
			}
			if (parts == 0) {
				SetStatus(NameOf(a_actor) + ": body, face and hair are all off. Press one of the Apply buttons.");
				return;
			}
			g_activeMode[id] = a_values.mode;

			if (a_values.mode == kTextureMode) {
				RunTexture(a_actor, a_values, parts);
			} else {
				RunShader(a_actor, a_values, parts);
			}
		}

		// ---------------------------------------------------------------- remembered characters
		// Characters with "Keep" on: stored in the SKSE co-save and put back after loads and 3D changes.
		// Guarded by g_lock.
		std::map<RE::FormID, Values> g_remember;
		std::map<RE::FormID, std::uint32_t> g_reapplyToken;  // newest scheduled re-apply per character
		std::set<RE::FormID> g_applied;                      // changed in this session: g_values is what they should show
		std::map<RE::FormID, Values> g_presetCopy;           // last values of an assigned preset, stored in the save:
		                                                     // used when the preset file is gone (mod reinstalled ...)

		// ---------------------------------------------------------------- RaceMenu
		constexpr RE::FormID kPlayerId = 0x14;
		std::atomic<bool> g_raceMenuOpen{ false };
		std::atomic<bool> g_raceMenuTakesOver{ true };
		// RaceMenu took the player over in this save: the mod leaves the player alone (also its assigned
		// look and Keep) until you apply something to the player in this menu again. Stored in the co-save.
		// Guarded by g_lock.
		bool g_playerReleased{ false };

		// player left alone right now? (RaceMenu open, or released by it)
		bool PlayerHandsOff()
		{
			if (g_raceMenuOpen) {
				return true;
			}
			std::lock_guard lock(g_lock);
			return g_playerReleased;
		}

		std::filesystem::path SettingsFile()
		{
			return std::filesystem::path("Data") / "SKSE" / "Plugins" / "FMPostRacemenu" / "Settings.ini";
		}

		void LoadSettings()
		{
			Settings st;
			if (auto text = SafeFile::Read(SettingsFile())) {
				std::istringstream in(*text);
				std::string line;
				while (std::getline(in, line)) {
					if (!line.empty() && line.back() == '\r') {
						line.pop_back();
					}
					const auto eq = line.find('=');
					if (line.empty() || line[0] == ';' || eq == std::string::npos) {
						continue;
					}
					const auto key = line.substr(0, eq);
					const auto val = line.substr(eq + 1);
					const bool on = val != "0";
					if (key == "raceMenuTakesOver") {
						st.raceMenuTakesOver = on;
					} else if (key == "winTextureMods") {
						st.winTextureMods = on;
					} else if (key == "winCustomSkins") {
						st.winCustomSkins = on;
					} else if (key == "expShaderMode") {
						st.expShaderMode = on;
					} else if (key == "expMeshSeam") {
						st.expMeshSeam = on;
					} else if (key == "expAutoNeck") {
						st.expAutoNeck = on;
					} else if (key == "expFullSet") {
						st.expFullSet = on;
					} else if (key == "expScreenExact") {
						st.expScreenExact = on;
					} else if (key == "skinRoots") {
						st.skinRoots = val;
					}
				}
			}
			g_raceMenuTakesOver = st.raceMenuTakesOver;
			{
				std::lock_guard lock(g_settingsLock);
				g_settings = st;
			}
			logger::info("Settings: RaceMenu takes over {}, wins over texture mods {}, wins over custom skins {}, experimental: shader {} mesh seam {} auto neck {} full set {}, skin roots {}",
				st.raceMenuTakesOver, st.winTextureMods, st.winCustomSkins, st.expShaderMode, st.expMeshSeam, st.expAutoNeck, st.expFullSet, st.skinRoots);
		}

		void SaveSettings()
		{
			const auto st = CurrentSettings();
			std::string err;
			const auto text = std::format(
				"; FMPostRacemenu settings\n"
				"raceMenuTakesOver={}\nwinTextureMods={}\nwinCustomSkins={}\n"
				"expShaderMode={}\nexpMeshSeam={}\nexpAutoNeck={}\nexpFullSet={}\nexpScreenExact={}\n"
				"; skin set folders, relative to Data, separated by ;\nskinRoots={}\n",
				st.raceMenuTakesOver ? 1 : 0, st.winTextureMods ? 1 : 0, st.winCustomSkins ? 1 : 0,
				st.expShaderMode ? 1 : 0, st.expMeshSeam ? 1 : 0, st.expAutoNeck ? 1 : 0, st.expFullSet ? 1 : 0, st.expScreenExact ? 1 : 0, st.skinRoots);
			if (!SafeFile::Write(SettingsFile(), text, err)) {
				logger::warn("{}", err);
			}
		}

		void Remember(RE::FormID a_id, const Values& a_values)
		{
			if (a_values.keep && (a_values.body || a_values.face || a_values.hair)) {
				g_remember[a_id] = a_values;
			} else {
				g_remember.erase(a_id);
			}
		}

		// game thread
		void RunFor(RE::FormID a_id, const Values& a_values, bool a_reset, int a_parts, bool a_quiet)
		{
			try {
				auto actor = RE::TESForm::LookupByID<RE::Actor>(a_id);
				if (!actor || !actor->Get3D(false)) {
					if (!a_quiet) {
						SetStatus("The character is not loaded near you.");
					}
					return;
				}
				t_quiet = a_quiet;
				Run(actor, a_values, a_reset, a_parts);
				t_quiet = false;
			} catch (const std::exception& e) {
				t_quiet = false;
				SetStatus(std::string("Error: ") + e.what());
			} catch (...) {
				t_quiet = false;
				SetStatus("Unknown error while changing the skin.");
			}
		}

		void QueueRun(bool a_reset, int a_parts)
		{
			auto task = SKSE::GetTaskInterface();
			if (!task) {
				return;
			}
			task->AddTask([a_reset, a_parts]() {
				g_applyQueued = false;
				Target target;
				Values values;
				{
					std::lock_guard lock(g_lock);
					target = g_target;
					if (auto it = g_values.find(target.id); it != g_values.end()) {
						values = it->second;
					}
				}
				if (target.id == 0) {
					SetStatus("Pick the player or an NPC first.");
					return;
				}
				if (target.id == kPlayerId && g_raceMenuOpen) {
					SetStatus("RaceMenu is open: the player is left to RaceMenu. Close it first.");
					return;
				}
				RunFor(target.id, values, a_reset, a_parts, false);
			});
		}

		// game thread: the values a character should have. This session's changes first, then its
		// assigned preset, then "Keep" from the save.
		std::optional<Values> Managed(RE::Actor* a_actor)
		{
			const auto id = a_actor->GetFormID();
			if (id == kPlayerId && PlayerHandsOff()) {
				return std::nullopt;  // RaceMenu's colours win
			}
			{
				std::lock_guard lock(g_lock);
				if (g_applied.contains(id)) {
					if (auto it = g_values.find(id); it != g_values.end()) {
						return it->second;
					}
				}
			}
			const auto base = a_actor->GetActorBase();
			if (auto preset = Assign::PresetFor(id, base ? base->GetFormID() : 0)) {
				Values v;
				std::string msg;
				if (Presets::Load(*preset, v, msg)) {
					Sanitize(v);
					std::lock_guard lock(g_lock);
					g_values[id] = v;
					g_applied.insert(id);
					g_presetCopy[id] = v;
					return v;
				}
				std::lock_guard lock(g_lock);
				if (auto it = g_presetCopy.find(id); it != g_presetCopy.end()) {
					logger::warn("Preset \"{}\" for {} not found - using the copy stored in the save", *preset, NameOf(a_actor));
					g_values[id] = it->second;
					g_applied.insert(id);
					return it->second;
				}
				logger::warn("Preset \"{}\" for {} not found", *preset, NameOf(a_actor));
			}
			std::lock_guard lock(g_lock);
			if (auto it = g_remember.find(id); it != g_remember.end()) {
				g_values[id] = it->second;
				g_applied.insert(id);
				return it->second;
			}
			return std::nullopt;
		}

		bool IsManagedActor(RE::Actor* a_actor)
		{
			const auto id = a_actor->GetFormID();
			if (id == kPlayerId && PlayerHandsOff()) {
				return false;
			}
			{
				std::lock_guard lock(g_lock);
				if (g_applied.contains(id) || g_remember.contains(id)) {
					return true;
				}
			}
			const auto base = a_actor->GetActorBase();
			return Assign::PresetFor(id, base ? base->GetFormID() : 0).has_value();
		}

		bool IsManaged(RE::FormID a_id)
		{
			auto actor = RE::TESForm::LookupByID<RE::Actor>(a_id);
			return actor && IsManagedActor(actor);
		}

		// does any wanted skin part of this character show the game's own material again?
		bool NeedsRepair(RE::Actor* a_actor, const Values& a_values)
		{
			auto it = g_originals.find(a_actor->GetFormID());
			static const std::unordered_map<RE::BSLightingShaderProperty*, Original> kNone;
			const auto& originals = it != g_originals.end() ? it->second : kNone;
			const int parts = (a_values.body ? kBody : 0) | (a_values.face ? kFace : 0) | (a_values.hair ? kHair : 0);
			for (auto& s : FindSkins(a_actor, originals)) {
				if (!Wanted(s, a_values, parts)) {
					continue;
				}
				auto o = originals.find(s.lsp);
				if (o == originals.end() || o->second.ours != s.lsp->material) {
					return true;
				}
				// texture mode: another mod put its own skin texture on our material
				auto now = static_cast<MatBase*>(s.lsp->material)->diffuseTexture.get();
				if (o->second.slot >= 0 && now && now != o->second.origDiffuse.get() && !Tex::IsSlotTexture(now)) {
					return true;
				}
			}
			return false;
		}

		// game thread: repair every managed character that is loaded
		void WatchTick()
		{
			std::vector<RE::Actor*> actors;
			if (auto player = RE::PlayerCharacter::GetSingleton()) {
				actors.push_back(player);
			}
			if (auto lists = RE::ProcessLists::GetSingleton()) {
				for (auto& h : lists->highActorHandles) {
					if (auto a = h.get().get()) {
						actors.push_back(a);
					}
				}
			}
			for (auto actor : actors) {
				if (!actor->Get3D(false) || !IsManagedActor(actor)) {
					continue;
				}
				auto values = Managed(actor);
				if (!values || !NeedsRepair(actor, *values)) {
					continue;
				}
				logger::info("Auto refresh: skin of {} was rebuilt by the game, putting it back", NameOf(actor));
				RunFor(actor->GetFormID(), *values, false, 0, true);
			}
		}

		std::atomic<bool> g_autoRefresh{ true };
		std::atomic<bool> g_watchQueued{ false };

		void QueueWatch()
		{
			if (!g_autoRefresh || g_watchQueued.exchange(true)) {
				return;
			}
			if (auto task = SKSE::GetTaskInterface()) {
				task->AddTask([]() {
					g_watchQueued = false;
					try {
						WatchTick();
					} catch (...) {
						logger::error("Auto refresh failed");
					}
				});
			} else {
				g_watchQueued = false;
			}
		}

		void WatchLoop()
		{
			while (true) {
				std::this_thread::sleep_for(std::chrono::milliseconds(1500));
				auto ui = RE::UI::GetSingleton();
				if (ui && ui->GameIsPaused()) {
					continue;  // menus open: nothing changes in the world
				}
				QueueWatch();
			}
		}

		// a few quick checks after an event (OStim scene start, undress ...), besides the regular one
		void WatchSoon()
		{
			std::thread([]() {
				for (int wait : { 400, 1200, 3000 }) {
					std::this_thread::sleep_for(std::chrono::milliseconds(wait));
					QueueWatch();
				}
			}).detach();
		}

		// put a character's own skin back after a short wait (the game builds the 3D first).
		// A newer request for the same character replaces an older one. Game thread.
		void ScheduleReapply(RE::FormID a_id, int a_delayMs)
		{
			if (!IsManaged(a_id)) {
				return;
			}
			std::uint32_t token;
			{
				std::lock_guard lock(g_lock);
				token = ++g_reapplyToken[a_id];
			}
			std::thread([a_id, a_delayMs, token]() {
				// the game builds new 3D (a body under clothes that come off, a new head) a bit later and not
				// always at once: try again a few times. Parts that are already done cost almost nothing.
				const int waits[] = { a_delayMs, 1000, 2500 };
				for (int wait : waits) {
					std::this_thread::sleep_for(std::chrono::milliseconds(wait));
					{
						std::lock_guard lock(g_lock);
						if (g_reapplyToken[a_id] != token) {
							return;  // a newer request took over
						}
					}
					auto task = SKSE::GetTaskInterface();
					if (!task) {
						return;
					}
					task->AddTask([a_id, token]() {
						{
							std::lock_guard lock(g_lock);
							if (g_reapplyToken[a_id] != token) {
								return;
							}
						}
						auto actor = RE::TESForm::LookupByID<RE::Actor>(a_id);
						if (!actor || !actor->Get3D(false)) {
							return;
						}
						auto values = Managed(actor);
						if (!values) {
							return;
						}
						RunFor(a_id, *values, false, 0, true);
					});
				}
			}).detach();
		}

		// game thread: RaceMenu opened. Put the player's original colours back so RaceMenu shows and saves
		// its own, and (setting on) reset the player's settings in this mod to default.
		void OnRaceMenuOpen()
		{
			auto player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return;
			}
			if (player->Get3D(false)) {
				int body = 0;
				int face = 0;
				ResetActor(player, body, face);
			}
			if (g_raceMenuTakesOver) {
				{
					std::lock_guard lock(g_lock);
					auto& v = g_values[kPlayerId];
					const int mode = v.mode;
					v = Values{};
					v.mode = mode;
					g_remember.erase(kPlayerId);
					g_presetCopy.erase(kPlayerId);
					g_applied.erase(kPlayerId);
					g_playerReleased = true;
				}
				logger::info("RaceMenu opened: the player's colours are RaceMenu's now; FMPostRacemenu settings for the player reset to default");
				SetStatus("RaceMenu took over the player: original colours back, the player's settings here are reset. "
						  "Apply something to the player here to take over again.");
			} else {
				logger::info("RaceMenu opened: the player is left alone until it closes");
				SetStatus("RaceMenu is open: the player is left alone until it closes.");
			}
		}

		void OnRaceMenuClose()
		{
			if (!g_raceMenuTakesOver) {
				logger::info("RaceMenu closed: putting the player's FMPostRacemenu colours back");
				ScheduleReapply(kPlayerId, 800);
			} else {
				logger::info("RaceMenu closed: the player keeps RaceMenu's colours");
			}
		}

		// ---------------------------------------------------------------- events
		class Events :
			public RE::BSTEventSink<RE::TESObjectLoadedEvent>,
			public RE::BSTEventSink<RE::TESEquipEvent>,
			public RE::BSTEventSink<SKSE::ModCallbackEvent>,
			public RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
		public:
			static Events* Get()
			{
				static Events singleton;
				return &singleton;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent* a_event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
			{
				if (a_event && a_event->loaded) {
					ScheduleReapply(a_event->formID, 800);
				}
				return RE::BSEventNotifyControl::kContinue;
			}

			// armor, hair or helmet changes rebuild the body or the head
			RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* a_event, RE::BSTEventSource<RE::TESEquipEvent>*) override
			{
				if (a_event && a_event->actor) {
					ScheduleReapply(a_event->actor->GetFormID(), 600);
				}
				return RE::BSEventNotifyControl::kContinue;
			}

			// RaceMenu (showracemenu / character creation): step aside so it never fights with us
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				if (!a_event || a_event->menuName != RE::RaceSexMenu::MENU_NAME) {
					return RE::BSEventNotifyControl::kContinue;
				}
				if (a_event->opening) {
					g_raceMenuOpen = true;
					if (auto task = SKSE::GetTaskInterface()) {
						task->AddTask([]() { OnRaceMenuOpen(); });
					}
				} else {
					g_raceMenuOpen = false;
					if (auto task = SKSE::GetTaskInterface()) {
						task->AddTask([]() { OnRaceMenuClose(); });
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}

			// OStim (and similar) scenes undress and redress characters: check a few times
			RE::BSEventNotifyControl ProcessEvent(const SKSE::ModCallbackEvent* a_event, RE::BSTEventSource<SKSE::ModCallbackEvent>*) override
			{
				if (a_event && a_event->eventName.c_str()) {
					const auto name = Lower(a_event->eventName.c_str());
					if (name.starts_with("ostim_") || name.starts_with("sexlab") || name.starts_with("anim") || name.contains("undress") || name.contains("strip")) {
						WatchSoon();
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		// ---------------------------------------------------------------- co-save
		constexpr std::uint32_t kRecord = 'FPRV';
		constexpr std::uint32_t kRecordVersion = 1;  // name/value list per character

		enum class Kind : std::uint8_t
		{
			kKeep = 0,        // "Keep" for this character in this save
			kPresetCopy = 1,  // copy of its assigned preset, in case the preset file goes missing
		};

		constexpr std::uint32_t kPlayerRecord = 'FPRP';

		void OnGameSave(SKSE::SerializationInterface* a_intfc)
		{
			{
				bool released;
				{
					std::lock_guard lock(g_lock);
					released = g_playerReleased;
				}
				if (a_intfc->OpenRecord(kPlayerRecord, 1)) {
					a_intfc->WriteRecordData(static_cast<std::uint8_t>(released ? 1 : 0));
				}
			}
			std::map<RE::FormID, Values> keep;
			std::map<RE::FormID, Values> copies;
			{
				std::lock_guard lock(g_lock);
				keep = g_remember;
				copies = g_presetCopy;
			}
			if (!a_intfc->OpenRecord(kRecord, kRecordVersion)) {
				logger::error("Could not write to the co-save");
				return;
			}
			a_intfc->WriteRecordData(static_cast<std::uint32_t>(keep.size() + copies.size()));
			auto put = [&](const std::map<RE::FormID, Values>& a_map, Kind a_kind) {
				for (auto& [id, values] : a_map) {
					a_intfc->WriteRecordData(id);
					a_intfc->WriteRecordData(static_cast<std::uint8_t>(a_kind));
					ValuesIO::Write(a_intfc, values);
				}
			};
			put(keep, Kind::kKeep);
			put(copies, Kind::kPresetCopy);
			logger::info("Saved {} remembered character(s) and {} preset copy(ies)", keep.size(), copies.size());
		}

		void OnGameLoad(SKSE::SerializationInterface* a_intfc)
		{
			std::map<RE::FormID, Values> keep;
			std::map<RE::FormID, Values> copies;
			std::uint32_t type, version, length;
			bool released = false;
			while (a_intfc->GetNextRecordInfo(type, version, length)) {
				if (type == kPlayerRecord) {
					std::uint8_t flag = 0;
					if (a_intfc->ReadRecordData(flag)) {
						released = flag != 0;
					}
					continue;
				}
				if (type != kRecord) {
					continue;
				}
				if (version != kRecordVersion) {
					logger::warn("Skipped an FMPostRacemenu save record of unknown version {}", version);
					continue;
				}
				std::uint32_t count = 0;
				a_intfc->ReadRecordData(count);
				if (count > 100000) {
					continue;
				}
				for (std::uint32_t i = 0; i < count; ++i) {
					RE::FormID oldId = 0, newId = 0;
					std::uint8_t kind = 0;
					Values v;
					if (!a_intfc->ReadRecordData(oldId) || !a_intfc->ReadRecordData(kind) || !ValuesIO::Read(a_intfc, v)) {
						logger::error("FMPostRacemenu save record is cut off after {} entries; the rest is skipped", i);
						break;
					}
					Sanitize(v);
					if (!a_intfc->ResolveFormID(oldId, newId)) {
						continue;  // the character's plugin is no longer loaded
					}
					(kind == static_cast<std::uint8_t>(Kind::kPresetCopy) ? copies : keep)[newId] = v;
				}
			}
			const auto n = keep.size();
			const auto c = copies.size();
			{
				std::lock_guard lock(g_lock);
				g_remember = std::move(keep);
				g_presetCopy = std::move(copies);
				g_playerReleased = released;
			}
			logger::info("Loaded {} remembered character(s) and {} preset copy(ies)", n, c);
		}

		void OnGameRevert(SKSE::SerializationInterface*)
		{
			std::lock_guard lock(g_lock);
			g_remember.clear();
			g_presetCopy.clear();
			g_applied.clear();  // a new session: assigned presets and Keep decide again
			g_values.clear();
			g_playerReleased = false;
		}

		void SetTarget(RE::Actor* a_actor)
		{
			Target t;
			t.id = a_actor->GetFormID();
			t.name = NameOf(a_actor);
			auto base = a_actor->GetActorBase();
			t.baseId = base ? base->GetFormID() : 0;
			if (a_actor->IsPlayerRef()) {
				Assign::SetPlayerName(t.name);
			}
			t.key = Assign::KeyOf(a_actor);
			if (t.key.empty()) {
				t.key = Assign::KeyOf(base);  // made in game: use its NPC record
				t.keyIsBase = true;
			}
			{
				std::lock_guard lock(g_lock);
				g_target = t;
				g_values.try_emplace(t.id);
			}
			SetStatus("Selected: " + t.name);
		}
	}

	void PickPlayer()
	{
		if (auto task = SKSE::GetTaskInterface()) {
			task->AddTask([]() {
				if (auto player = RE::PlayerCharacter::GetSingleton()) {
					SetTarget(player);
				}
			});
		}
	}

	void PickConsole()
	{
		if (auto task = SKSE::GetTaskInterface()) {
			task->AddTask([]() {
				auto ref = RE::Console::GetSelectedRef();
				auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				if (!actor) {
					SetStatus("No NPC selected. Open the console (~), click an NPC, close the console and try again.");
					return;
				}
				SetTarget(actor);
			});
		}
	}

	Target GetTarget()
	{
		std::lock_guard lock(g_lock);
		return g_target;
	}

	Values GetValues(RE::FormID a_id)
	{
		std::lock_guard lock(g_lock);
		if (auto it = g_values.find(a_id); it != g_values.end()) {
			return it->second;
		}
		if (auto it = g_remember.find(a_id); it != g_remember.end()) {
			return it->second;  // kept in the save, not put back yet
		}
		return {};
	}

	void SetValues(RE::FormID a_id, const Values& a_values)
	{
		Values v = a_values;
		Sanitize(v);
		std::lock_guard lock(g_lock);
		g_values[a_id] = v;
		if (g_remember.contains(a_id) || !a_values.keep) {
			Remember(a_id, v);  // keep the stored copy up to date (or drop it when Keep is off)
		}
	}

	void Apply(int a_parts)
	{
		{
			std::lock_guard lock(g_lock);
			auto& v = g_values[g_target.id];
			if (a_parts & kBody) {
				v.body = true;
			}
			if (a_parts & kFace) {
				v.face = true;
			}
			if (a_parts & kHair) {
				v.hair = true;
			}
			if (g_target.id != 0) {
				Remember(g_target.id, v);
				g_applied.insert(g_target.id);
				if (g_target.id == kPlayerId && !g_raceMenuOpen) {
					g_playerReleased = false;  // you change the player here again: this mod takes over again
				}
			}
		}
		if (a_parts != 0) {
			QueueRun(false, a_parts);
			return;
		}
		// live preview: the menu calls this every frame while a slider moves, keep one task in the queue
		if (!g_applyQueued.exchange(true)) {
			QueueRun(false, 0);
		}
	}

	void Reset()
	{
		{
			std::lock_guard lock(g_lock);
			auto& v = g_values[g_target.id];
			const int mode = v.mode;
			const bool keep = v.keep;
			v = Values{};
			v.mode = mode;
			v.keep = keep;
			g_remember.erase(g_target.id);
			g_applied.erase(g_target.id);
		}
		QueueRun(true, 0);
	}

	std::string Status()
	{
		std::lock_guard lock(g_lock);
		return g_status;
	}

	void Install()
	{
		if (auto ser = SKSE::GetSerializationInterface()) {
			ser->SetUniqueID('FMPR');
			ser->SetSaveCallback(OnGameSave);
			ser->SetLoadCallback(OnGameLoad);
			ser->SetRevertCallback(OnGameRevert);
		}
	}

	void OnDataLoaded()
	{
		LoadSettings();
		if (auto ui = RE::UI::GetSingleton()) {
			ui->AddEventSink<RE::MenuOpenCloseEvent>(Events::Get());
		}
		if (Win::ModuleLoaded(L"FM-SkinTone.dll")) {
			logger::warn("FM-SkinTone.dll is loaded too: both mods recolour the same skin. Use one of them.");
		}
		Assign::Load();
		if (auto src = SKSE::GetModCallbackEventSource()) {
			src->AddEventSink(Events::Get());
		}
		std::thread(WatchLoop).detach();
		if (auto holder = RE::ScriptEventSourceHolder::GetSingleton()) {
			holder->AddEventSink<RE::TESObjectLoadedEvent>(Events::Get());
			holder->AddEventSink<RE::TESEquipEvent>(Events::Get());
		}
	}

	void OnPreLoad()
	{
		// the old 3D goes away: forget what we changed on it and free the texture slots
		for (auto& [id, list] : g_originals) {
			for (auto& [lsp, orig] : list) {
				if (orig.slot >= 0) {
					Tex::Release(orig.slot, orig.ours);
				}
				if (orig.tintSlot >= 0) {
					Tex::Release(orig.tintSlot, orig.ours);
				}
				for (int m : orig.mapSlot) {
					Tex::Release(m, orig.ours);
				}
			}
		}
		g_originals.clear();
		g_activeMode.clear();
		g_seams.clear();
	}

	void OnPostLoad()
	{
		if (auto player = RE::PlayerCharacter::GetSingleton()) {
			Assign::SetPlayerName(NameOf(player));
		}
		std::vector<RE::FormID> ids;
		{
			std::lock_guard lock(g_lock);
			for (auto& [id, v] : g_remember) {
				ids.push_back(id);
			}
		}
		for (auto& e : Assign::List()) {
			if (e.id != 0) {
				ids.push_back(e.id);  // an NPC record id only matters through loaded copies, which the load event covers
			}
		}
		for (auto id : ids) {
			ScheduleReapply(id, 1500);
		}
		SetStatus(ids.empty() ? "Pick the player or an NPC." :
		                        std::format("Putting the skin back on up to {} character(s).", ids.size()));
	}
}

namespace FMST
{
	std::optional<std::string> AssignedPreset(const Target& a_target)
	{
		if (a_target.id == 0) {
			return std::nullopt;
		}
		return Assign::PresetFor(a_target.id, a_target.baseId);
	}

	bool AssignPreset(const std::string& a_preset, std::string& a_message)
	{
		const auto target = GetTarget();
		if (target.id == 0) {
			a_message = "Pick the player or an NPC first.";
			return false;
		}
		Values v;
		if (!Presets::Load(a_preset, v, a_message)) {
			return false;
		}
		const RE::FormID id = target.keyIsBase ? target.baseId : target.id;
		if (!Assign::Set(target.key, target.name, a_preset, id, a_message)) {
			return false;
		}
		SetValues(target.id, v);
		Apply(kAllParts);
		return true;
	}

	bool Unassign(const std::string& a_key, std::string& a_message)
	{
		return Assign::Remove(a_key, a_message);
	}

	std::string PlayerName()
	{
		return Assign::PlayerName();
	}

	Values HairView(const Values& a_values)
	{
		Values v = a_values;
		v.tone = a_values.hairTone;
		std::copy_n(a_values.hairColor, 3, v.color);
		v.contrast = a_values.hairContrast;
		v.saturation = a_values.hairSaturation;
		v.opacity = a_values.hairOpacity;
		v.exactColor = a_values.hairExact;
		std::copy_n(a_values.hairTarget, 3, v.target);
		v.detail = a_values.hairDetail;
		v.detailSize = a_values.hairDetailSize;
		v.gloss = a_values.hairGloss;
		std::copy_n(a_values.hairGlossColor, 3, v.glossColor);
		v.shineSize = a_values.hairShineSize;
		// skin-only light settings leave hair as it is
		v.warmth = 1.0f;
		v.rim = 1.0f;
		v.faceTone = 1.0f;
		std::fill_n(v.faceColor, 3, 1.0f);
		return v;
	}

	Values HeadView(const Values& a_values)
	{
		if (!a_values.headIndependent) {
			return a_values;
		}
		Values v = a_values;
		v.tone = a_values.headTone;
		std::copy_n(a_values.headColor, 3, v.color);
		v.contrast = a_values.headContrast;
		v.saturation = a_values.headSaturation;
		v.exactColor = a_values.headExact;
		std::copy_n(a_values.headTarget, 3, v.target);
		v.detail = a_values.headDetail;
		v.detailSize = a_values.headDetailSize;
		v.autoMatch = false;  // its own colour: no matching to the body
		return v;
	}

	void SetRaceMenuTakesOver(bool a_on)
	{
		g_raceMenuTakesOver = a_on;
		{
			std::lock_guard lock(g_settingsLock);
			g_settings.raceMenuTakesOver = a_on;
		}
		SaveSettings();
	}

	Settings GetSettings()
	{
		return CurrentSettings();
	}

	void SetSettings(const Settings& a_settings)
	{
		bool rootsChanged;
		{
			std::lock_guard lock(g_settingsLock);
			rootsChanged = g_settings.skinRoots != a_settings.skinRoots;
			g_settings = a_settings;
		}
		g_raceMenuTakesOver = a_settings.raceMenuTakesOver;
		SaveSettings();
		if (rootsChanged) {
			std::lock_guard lock(g_setsLock);
			g_setsScanned = false;
		}
	}

	std::vector<SkinSet> SkinSets(bool a_rescan)
	{
		bool scanned;
		{
			std::lock_guard lock(g_setsLock);
			scanned = g_setsScanned;
		}
		if (!scanned || a_rescan) {
			ScanSets();
		}
		std::lock_guard lock(g_setsLock);
		return g_sets;
	}

	bool GetRaceMenuTakesOver()
	{
		return g_raceMenuTakesOver;
	}

	bool RaceMenuOpen()
	{
		return g_raceMenuOpen;
	}

	bool FMSkinToneLoaded()
	{
		return Win::ModuleLoaded(L"FM-SkinTone.dll");
	}

	bool SavePlayerLook(bool a_thisCharacterOnly, std::string& a_message)
	{
		constexpr RE::FormID kPlayer = 0x14;
		const auto name = Assign::PlayerName();
		if (a_thisCharacterOnly && name.empty()) {
			a_message = "Pick the player first (Player button), so the mod knows your character's name.";
			return false;
		}
		// preset names allow letters, digits, space, - and _ only
		std::string clean;
		for (unsigned char c : name) {
			if (std::isalnum(c) || c == ' ' || c == '-' || c == '_') {
				clean.push_back(static_cast<char>(c));
			}
		}
		const std::string preset = a_thisCharacterOnly ? "My look - " + (clean.empty() ? std::string("player") : clean) : "My look";
		const std::string key = a_thisCharacterOnly ? Assign::PlayerKey(name) : "player";
		const std::string label = a_thisCharacterOnly ? name + " (this character)" : "Player (every character)";

		Values v = GetValues(kPlayer);
		v.body = true;
		v.face = true;
		if (!Presets::Save(preset, v, a_message)) {
			return false;
		}
		if (!Assign::Set(key, label, preset, kPlayer, a_message)) {
			return false;
		}
		{
			std::lock_guard lock(g_lock);
			g_presetCopy[kPlayer] = v;
			g_playerReleased = false;  // you chose a look here: this mod takes the player over again
		}
		a_message = a_thisCharacterOnly ?
		                std::format("Saved. {} gets this look in every save (preset \"{}\").", name, preset) :
		                std::format("Saved. Every character you play gets this look in every save (preset \"{}\").", preset);
		logger::info("{}", a_message);
		return true;
	}
}

namespace FMST
{
	void RefreshNearby(float a_radius)
	{
		if (g_nearbyQueued.exchange(true)) {
			return;
		}
		auto task = SKSE::GetTaskInterface();
		if (!task) {
			g_nearbyQueued = false;
			return;
		}
		task->AddTask([a_radius]() {
			g_nearbyQueued = false;
			std::vector<NearbyActor> list;
			auto player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return;
			}
			auto state = [](RE::Actor* a_actor) -> std::string {
				const auto id = a_actor->GetFormID();
				const auto base = a_actor->GetActorBase();
				if (auto preset = Assign::PresetFor(id, base ? base->GetFormID() : 0)) {
					return "preset " + *preset;
				}
				std::lock_guard lock(g_lock);
				if (g_remember.contains(id)) {
					return "kept";
				}
				if (g_applied.contains(id)) {
					return "changed";
				}
				return {};
			};
			list.push_back({ player->GetFormID(), NameOf(player) + " (you)", 0.0f, state(player) });
			if (auto lists = RE::ProcessLists::GetSingleton()) {
				const auto pos = player->GetPosition();
				for (auto& h : lists->highActorHandles) {
					auto actor = h.get().get();
					if (!actor || actor->IsDead() || !actor->Get3D(false)) {
						continue;
					}
					const float d = pos.GetDistance(actor->GetPosition());
					if (d > a_radius) {
						continue;
					}
					list.push_back({ actor->GetFormID(), NameOf(actor), d, state(actor) });
				}
			}
			std::sort(list.begin() + 1, list.end(), [](const NearbyActor& a, const NearbyActor& b) { return a.distance < b.distance; });
			std::lock_guard lock(g_lock);
			g_nearby = std::move(list);
		});
	}

	std::vector<NearbyActor> GetNearby()
	{
		std::lock_guard lock(g_lock);
		return g_nearby;
	}

	void PickId(RE::FormID a_id)
	{
		if (auto task = SKSE::GetTaskInterface()) {
			task->AddTask([a_id]() {
				auto actor = RE::TESForm::LookupByID<RE::Actor>(a_id);
				if (!actor) {
					SetStatus("That character is gone.");
					return;
				}
				SetTarget(actor);
			});
		}
	}

	void SetAutoRefresh(bool a_on)
	{
		g_autoRefresh = a_on;
	}

	bool GetAutoRefresh()
	{
		return g_autoRefresh;
	}
}
