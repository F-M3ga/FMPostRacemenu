#pragma once

// Texture mode: a recoloured copy of a skin's diffuse texture, made at run time.
// The original texture file is read (loose or from a BSA), decoded and recoloured on a worker
// thread, then uploaded as a new GPU texture. Nothing is written to disk.
// The copy is shown through one of the placeholder textures that ship with the mod
// (textures\FMPostRacemenu\slotNN.dds), so the game handles it like any other texture.
namespace FMST::Tex
{
	struct Params
	{
		float tone{ 1.0f };        // brightness: 0 = black, 1 = unchanged, 2 = twice as bright
		float contrast{ 1.0f };    // >1 deepens dark parts, <1 lifts them
		float saturation{ 1.0f };  // 0 = grey, 1 = unchanged
		float color[3]{ 1.0f, 1.0f, 1.0f };
		float opacity{ 1.0f };  // 0 = original texture, 1 = full recolour

		// exact colour: the colour multipliers are measured from the texture so its average skin colour
		// becomes `target`; tone and color then only fine-tune on top of that (1 = exact)
		bool exact{ false };
		float target[3]{ 0.5f, 0.4f, 0.35f };
		// the skin tint colour the skin shader mixes into this texture (the character's skin colour).
		// Exact colour aims at what the shader draws, so the picked colour is what you see (before light).
		// Below 0: aim at the texture itself.
		float shaderTint[3]{ -1.0f, -1.0f, -1.0f };
		bool hairShader{ false };  // the hair shader multiplies texture and tint; the skin shader mixes them

		// dye (hair exact colour): every pixel becomes `target`, keeping only how much lighter or darker it is
		// than the texture's average. Works on very dark or black hair textures (the shape is in the alpha).
		bool dye{ false };

		bool copy{ false };
		// applied after the face match, so the match can not undo it (neck seam tab, whole head)
		float after[3]{ 1.0f, 1.0f, 1.0f };
		float afterSaturation{ 1.0f };  // no colour work at all: the texture is shown as it is (skin set normal / specular maps)

		float detail{ 0.0f };      // -1 smooth (blur) .. 1 sharp, after the recolour
		float detailSize{ 1.0f };  // the size of the details it works on (1 = pores and small spots)

		bool operator==(const Params&) const = default;
	};

	// Face matching: the face texture is nudged per colour channel until the face, as the skin
	// shader draws it, has the same average colour as the body.
	struct Match
	{
		bool on{ false };
		float strength{ 1.0f };            // 0 = off, 1 = full match
		std::string bodyPath;              // the body's original diffuse
		Params bodyParams;                 // how the body is recoloured
		float bodyTint[3]{ 1, 1, 1 };      // the body's skin tint colour (shader constant)
		std::string faceTintPath;          // the face's FaceGen tint texture, if it is a file
		float faceTintFallback[3]{ 1, 1, 1 };  // used when there is no tint file (the player)
		bool tintRecolored{ false };       // the tint (makeup) texture is recoloured too
		Params tintParams;                 // ... with these values

		bool operator==(const Match&) const = default;
	};

	// which texture of the material a slot replaces
	enum Field : int
	{
		kDiffuse = 0,
		kFaceTintTex = 1,   // FaceGen tint (makeup)
		kNormal = 2,        // _msn / _n
		kRimSoft = 3,       // subsurface / soft lighting (_sk on skin)
		kSpecBack = 4,      // specular / back lighting (_s)
		kFaceDetail = 5,    // FaceGen detail map
		kFaceSubsurface = 6 // FaceGen subsurface (_sk on the head)
	};

	// Neck seam blend: the colour near the seam between head and body is nudged so both meet.
	// `mult` is how the head should change to look like the body there (head x mult = body); this texture
	// gets mult ^ exponent (head: 0..1, body: -1..0, 0 = no blend), full at the seam, fading out over `width`.
	struct Seam
	{
		float exponent{ 0.0f };
		float mult[3]{ 1.0f, 1.0f, 1.0f };  // manual part of the correction
		float width{ 0.15f };               // how far the blend reaches (texture size = 1)
		float saturation{ 1.0f };           // saturation change at the seam (same split as mult)
		bool fromBottom{ true };            // no mesh seam: blend from the bottom edge (head) or the top edge (body)
		std::vector<float> uv;              // seam points in this texture (u, v, u, v ...), from the meshes

		// auto: measure the colours on both sides of the seam (as the skin shader draws them) and add the
		// correction that makes them equal
		bool autoOn{ false };
		std::vector<float> pairs;  // head u, v, body u, v for each seam point
		std::string bodyPath;
		Params bodyParams;
		float bodyTint[3]{ 1, 1, 1 };
		std::string headPath;
		Params headParams;
		Match headMatch;           // the head's face match (may be off)
		std::string headTintPath;  // FaceGen tint (makeup) texture of the head, if it is a file
		float headTintFallback[3]{ 1, 1, 1 };

		bool operator==(const Seam&) const = default;
	};

	// main thread: (re)colour the diffuse texture of this property's material.
	// a_slot: -1 takes a free slot; the slot index is written back.
	// When the copy is ready the material's diffuse texture is swapped, but only if the property
	// still shows a_ours (so nothing happens when the game rebuilt the character meanwhile).
	// a_field: which texture of the material the copy replaces (Field; 1 = the FaceGen tint / makeup)
	bool Request(RE::BSLightingShaderProperty* a_lsp, RE::BSShaderMaterial* a_ours, const std::string& a_path,
		const Params& a_params, const Match& a_match, int& a_slot, int a_field = kDiffuse, const Seam& a_seam = {});

	// a file exists (loose, through the game's file system, so mod managers work) - main thread, cached
	bool LooseFileExists(const std::string& a_dataPath);

	// main thread: free a slot (the caller puts the original diffuse back)
	// a_ours: only this material stops using the slot (it stays for the other parts that share it);
	// nullptr frees the slot for everyone
	void Release(int a_slot, RE::BSShaderMaterial* a_ours = nullptr);

	bool IsSlotTexture(RE::NiSourceTexture* a_tex);
	int FreeSlots();
	int Pending();
	std::string LastError();
	void ClearError();
	void ClearCache();  // frees the decoded originals kept in memory

	// "data\textures\x.dds", "textures/x.dds" or "x.dds" -> "textures\x.dds"
	std::string NormalizePath(std::string a_path);
}
