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

		// neck seam (head texture): multiplies the colour, full at the bottom edge (the neck), fading out
		// smoothly upwards over neckHeight of the texture
		float neck[3]{ 1.0f, 1.0f, 1.0f };
		float neckHeight{ 0.0f };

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

	// main thread: (re)colour the diffuse texture of this property's material.
	// a_slot: -1 takes a free slot; the slot index is written back.
	// When the copy is ready the material's diffuse texture is swapped, but only if the property
	// still shows a_ours (so nothing happens when the game rebuilt the character meanwhile).
	// a_faceTint: the copy replaces the FaceGen tint texture (makeup) instead of the diffuse
	bool Request(RE::BSLightingShaderProperty* a_lsp, RE::BSShaderMaterial* a_ours, const std::string& a_path,
		const Params& a_params, const Match& a_match, int& a_slot, bool a_faceTint = false);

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
