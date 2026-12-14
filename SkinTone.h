#pragma once

// FMPostRacemenu: changes the skin and hair colours of a character while the game runs, after RaceMenu.
// Game files are never changed. With "Keep" on, the settings of a character are stored in the
// SKSE co-save of your save game and put back after loading, cell changes and armor changes.
// Presets are separate files, made only when you save one.
namespace FMST
{
	enum Part : int
	{
		kBody = 1,
		kFace = 2,
		kHair = 4,  // hair, and brows / beard when they follow the hair (the game's hair shader, wigs too)
		kAllParts = kBody | kFace | kHair,
	};

	enum Mode : int
	{
		kShaderMode = 0,   // changes the skin shader values (fast, light)
		kTextureMode = 1,  // makes a recoloured copy of the skin textures in memory (strongest, true black possible)
	};

	struct Values
	{
		int mode{ kTextureMode };  // 0.8: texture mode is the default (shader mode can turn the face too dark)

		// both modes
		float tone{ 1.0f };                  // 0 = darkest, 1 = unchanged, 2 = lighter
		float color[3]{ 1.0f, 1.0f, 1.0f };  // multiplies the skin colour

		// texture mode
		float contrast{ 1.0f };    // >1 deepens the dark parts
		float saturation{ 1.0f };  // 0 = grey, 1 = unchanged

		// face
		float faceTone{ 1.0f };                  // extra tone for the face only (fixes a neck seam)
		float faceColor[3]{ 1.0f, 1.0f, 1.0f };  // extra colour for the face only
		bool faceFollows{ true };                // shader mode: the face uses the body's tint maths
		bool autoMatch{ true };                  // texture mode: measure and match the face to the body
		float matchStrength{ 1.0f };

		// light (both modes)
		float warmth{ 1.0f };  // soft lighting (the warm, brownish glow through the skin)
		float rim{ 1.0f };     // rim light around the edges of the body
		float gloss{ 1.0f };   // specular shine
		float glossColor[3]{ 1.0f, 1.0f, 1.0f };

		// which parts are changed (set by Apply body / Apply face)
		bool body{ true };
		bool face{ true };
		// remember for this character in this save and put it back after loading, cell changes and armor changes
		bool keep{ true };

		// how much of the new skin colour shows: 0 = original skin, 1 = full change (keep last: co-save layout)
		float opacity{ 1.0f };
		bool genitals{ false };  // also recolour schlong / genital meshes (futa); keep after opacity: co-save layout

		// 0.7 (new fields only at the end: co-save layout)
		float shineSize{ 1.0f };      // size of the shine spot: >1 bigger and softer, <1 smaller and sharper
		bool recolorMakeup{ false };  // texture mode: also recolour the face tint (makeup) of NPCs

		// 0.8
		bool exactColor{ false };                    // texture mode: the skin's average colour becomes `target`
		float target[3]{ 0.53f, 0.42f, 0.38f };      // that colour (0..1, as a colour picker shows it)
		float detail{ 0.0f };                        // texture mode: -1 smooth (blur) .. 0 unchanged .. 1 sharp
		float detailSize{ 1.0f };                    // size of the details that smooth / sharp works on
		bool glossFollows{ true };                   // smoother skin gets a softer, bigger shine; sharper a smaller one

		// hair: the same controls as the skin, for every mesh with the game's hair shader (hair, brows,
		// beards, wigs). Shader mode changes the hair colour (tint); texture mode recolours the hair texture.
		bool hair{ true };
		float hairTone{ 1.0f };
		float hairColor[3]{ 1.0f, 1.0f, 1.0f };
		float hairContrast{ 1.0f };
		float hairSaturation{ 1.0f };
		float hairOpacity{ 1.0f };
		bool hairExact{ false };
		float hairTarget[3]{ 0.30f, 0.20f, 0.14f };
		float hairDetail{ 0.0f };
		float hairDetailSize{ 1.0f };
		float hairGloss{ 1.0f };
		float hairGlossColor[3]{ 1.0f, 1.0f, 1.0f };
		float hairShineSize{ 1.0f };
		bool browsFollow{ true };  // brows get the hair settings (off: brows keep their own colour)
		bool beardFollow{ true };  // beard / facial hair get the hair settings

		// head: off = the head follows the skin (with faceTone / faceColor as offset); on = its own settings
		bool headIndependent{ false };
		float headTone{ 1.0f };
		float headColor[3]{ 1.0f, 1.0f, 1.0f };
		float headContrast{ 1.0f };
		float headSaturation{ 1.0f };
		bool headExact{ false };
		float headTarget[3]{ 0.53f, 0.42f, 0.38f };
		float headDetail{ 0.0f };
		float headDetailSize{ 1.0f };
		float headGloss{ 1.0f };  // gloss of the head against the body (a shine difference shows as a seam too)

		// neck seam (texture mode): the bottom of the head texture (the neck) is nudged towards the body,
		// fading out smoothly towards the face
		float neckTone{ 1.0f };    // 0.8 .. 1.2
		float neckWarmth{ 0.0f };  // -1 cooler .. 1 warmer
		float neckHeight{ 0.15f }; // how far up the head texture the change reaches (part of its height)

		// 0.3
		bool neckHead{ true };    // blend the neck end of the head
		bool neckBody{ false };   // blend the neck end of the body (top of the body skin)
		bool neckAuto{ false };   // experimental: measure both sides of the seam and match them
		char skinSet[160]{};      // skin source: a skin set folder (relative to Data); empty = as it is
		char headSet[160]{};      // head source when the head is independent: empty = same as the skin, "-" = as it is

		// 0.4: neck seam tab
		int seamScope{ 0 };                   // 0 = the whole head, 1 = only the neck zone (blend)
		float seamColor[3]{ 1.0f, 1.0f, 1.0f };  // head against the body, per channel (neckTone = brightness)
		float seamSaturation{ 1.0f };
		float seamStrength{ 1.0f };           // 0 = no seam change, 1 = full
		char headFile[260]{};                 // head texture chosen by path (Data relative, or a full path); wins over sets

		// 0.5: head light against the body
		float headWarmth{ 1.0f };        // subsurface (warm glow) of the head x the skin's
		float headRim{ 1.0f };           // rim light of the head x the skin's
		bool headLightFromBody{ false };  // the head gets exactly the body's light values (subsurface, rim, gloss, shine)

		// 0.6 (experimental): screen calibration of the exact colours, so a spot on screen shows the picked colour
		float screenSkin[3]{ 1.0f, 1.0f, 1.0f };
		float screenHair[3]{ 1.0f, 1.0f, 1.0f };
	};

	// mod-wide settings (Data\SKSE\Plugins\FMPostRacemenu\Settings.ini)
	struct Settings
	{
		bool raceMenuTakesOver{ true };  // RaceMenu wins over this mod for the player (= "wins over RaceMenu" off)
		bool winTextureMods{ true };     // keep our look when another mod puts another skin texture on a character
		bool winCustomSkins{ false };    // skin sets also replace custom follower skins
		// experimental features (Troubleshoot tab)
		bool expShaderMode{ false };  // shader mode (no texture copy; can make the face too dark)
		bool expMeshSeam{ false };    // neck seam follows the real seam from the meshes instead of the texture edge
		bool expAutoNeck{ false };    // auto neck match (needs the meshes too)
		bool expFullSet{ false };     // skin sets also bring their normal / specular / subsurface maps
		bool expScreenExact{ false };  // "exact on screen": calibrate skin / hair exact colours on a picked spot
		std::string skinRoots{ "BodySkin;textures\\BodyChange;textures\\FMPostRacemenu\\Skins" };
	};
	Settings GetSettings();
	void SetSettings(const Settings& a_settings);

	// skin sets: folders with skin textures (femalebody_1.dds, femalehead.dds ...) under the skin roots
	struct SkinSet
	{
		std::string id;    // folder, relative to Data
		std::string name;  // for the menu
	};
	std::vector<SkinSet> SkinSets(bool a_rescan = false);

	// the head's controls: the skin's, or its own when headIndependent is on
	Values HeadView(const Values& a_values);

	// the hair controls as a skin Values (so the same code changes both)
	Values HairView(const Values& a_values);

	// RaceMenu (showracemenu, the character creation menu): the player is put back to the original
	// colours when it opens, and the mod leaves the player alone until it closes, so RaceMenu shows and
	// saves its own colours. The player's settings in this mod are reset to default.
	void SetRaceMenuTakesOver(bool a_on);
	bool GetRaceMenuTakesOver();
	bool RaceMenuOpen();
	bool FMSkinToneLoaded();  // FM-SkinTone.dll is loaded too (both would recolour the same skin)

	// every value inside its allowed range; broken numbers (NaN, inf) back to their default
	void Sanitize(Values& a_values);
	static_assert(std::is_trivially_copyable_v<Values>);

	struct Target
	{
		RE::FormID id{ 0 };
		RE::FormID baseId{ 0 };
		std::string name;
		std::string key;  // for preset assignments: the character, or its base when it was made in game
		bool keyIsBase{ false };
	};

	// all of these may be called from the menu (render) thread: the game work runs as an SKSE task
	void PickPlayer();
	void PickConsole();
	Target GetTarget();

	Values GetValues(RE::FormID a_id);
	void SetValues(RE::FormID a_id, const Values& a_values);

	// apply the target's values. a_parts = 0: the parts that are switched on (live preview);
	// kBody / kFace / kAllParts: switch those parts on and change only them now
	void Apply(int a_parts = 0);
	void Reset();  // put the target's original skin back and forget it

	// game lifecycle (main.cpp)
	void Install();       // save game data, at SKSE load
	void OnDataLoaded();  // game events
	void OnPreLoad();   // before a save loads: forget the old 3D
	void OnPostLoad();  // after a save loaded: put remembered skins back

	std::string Status();

	// characters near the player, for the menu (refreshed on the game thread)
	struct NearbyActor
	{
		RE::FormID id{ 0 };
		std::string name;
		float distance{ 0.0f };  // game units
		std::string state;       // "preset X", "kept", "changed" or empty
	};
	void RefreshNearby(float a_radius);
	std::vector<NearbyActor> GetNearby();
	void PickId(RE::FormID a_id);

	// watch the characters this mod manages and repair their skin when the game rebuilt it
	// (clothes, OStim scenes, race menu, transformations ...)
	void SetAutoRefresh(bool a_on);
	bool GetAutoRefresh();

	// preset assignments (Assignments.json): the character always gets this preset, in every save.
	// An assignment wins over "Keep".
	std::optional<std::string> AssignedPreset(const Target& a_target);
	bool AssignPreset(const std::string& a_preset, std::string& a_message);  // to the selected character, and apply now
	bool Unassign(const std::string& a_key, std::string& a_message);

	// "My look": saves the player's current settings as a preset and assigns it to the player in every save.
	// a_thisCharacterOnly: only this player character (by name), not every character you play
	bool SavePlayerLook(bool a_thisCharacterOnly, std::string& a_message);
	std::string PlayerName();
}
