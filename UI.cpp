#include "UI.h"
#include "Presets.h"
#include "SkinTone.h"
#include "TextureMode.h"
#include "Assign.h"
#include "Palette.h"

#include "SKSEMenuFramework.h"

namespace FMST::UI
{
	namespace
	{
		using namespace ImGuiMCP;

		const ImVec4 kGrey{ 0.65f, 0.65f, 0.65f, 1.0f };
		const ImVec4 kWarn{ 1.0f, 0.75f, 0.3f, 1.0f };
		const ImVec4 kGreen{ 0.45f, 0.9f, 0.5f, 1.0f };

		bool g_live{ true };

		// presets (menu thread only)
		char g_presetName[64]{};
		std::vector<std::string> g_presets;
		int g_presetIndex{ -1 };
		bool g_presetsLoaded{ false };
		std::string g_presetMessage;

		void Tip(const char* a_text)
		{
			if (IsItemHovered()) {
				SetTooltip("%s", a_text);
			}
		}

		// label on its own line, so it is never cut off by a narrow menu
		bool Slider(const char* a_label, const char* a_id, float* a_value, float a_min, float a_max, const char* a_tip)
		{
			Text("%s", a_label);
			Tip(a_tip);
			SetNextItemWidth(-1.0f);
			bool changed = SliderFloat(a_id, a_value, a_min, a_max, "%.2f");
			Tip(a_tip);
			return changed;
		}

		bool ColorRow(const char* a_label, const char* a_id, float a_col[3], const char* a_tip)
		{
			Text("%s", a_label);
			Tip(a_tip);
			SetNextItemWidth(-80.0f);  // room for the White button
			bool changed = ColorEdit3(a_id, a_col);
			Tip(a_tip);
			SameLine();
			PushID(a_id);
			if (Button("White")) {
				a_col[0] = a_col[1] = a_col[2] = 1.0f;
				changed = true;
			}
			PopID();
			Tip("Back to no colour change.");
			return changed;
		}

		void RefreshPresets()
		{
			g_presets = Presets::List();
			g_presetsLoaded = true;
			if (g_presetIndex >= static_cast<int>(g_presets.size())) {
				g_presetIndex = -1;
			}
		}

		int g_assignIndex{ -1 };

		// returns true when a preset was loaded into a_v
		bool PresetSection(Values& a_v)
		{
			if (!g_presetsLoaded) {
				RefreshPresets();
			}
			bool loaded = false;
			const auto target = GetTarget();

			// load first: what most people come for
			SetNextItemWidth(-150.0f);
			const char* preview = g_presetIndex >= 0 ? g_presets[g_presetIndex].c_str() : (g_presets.empty() ? "(no presets yet)" : "(pick a preset)");
			if (BeginCombo("##presetlist", preview)) {
				for (int i = 0; i < static_cast<int>(g_presets.size()); ++i) {
					if (Selectable(g_presets[i].c_str(), i == g_presetIndex)) {
						g_presetIndex = i;
						std::snprintf(g_presetName, sizeof(g_presetName), "%s", g_presets[i].c_str());
					}
				}
				EndCombo();
			}
			SameLine();
			BeginDisabled(g_presetIndex < 0);
			if (Button("Load")) {
				loaded = Presets::Load(g_presets[g_presetIndex], a_v, g_presetMessage);
			}
			Tip("Puts this preset on the character now.");
			SameLine();
			if (Button("Assign")) {
				AssignPreset(g_presets[g_presetIndex], g_presetMessage);
			}
			Tip("This character always gets this preset: in every save, after loading, cell changes and armor changes. "
				"An assigned preset wins over Keep.");
			EndDisabled();

			// all assignments as a dropdown
			const auto list = Assign::List();
			SetNextItemWidth(-150.0f);
			std::string assignPreview = list.empty() ? "(no assignments)" : std::format("All assignments ({})", list.size());
			if (g_assignIndex >= static_cast<int>(list.size())) {
				g_assignIndex = -1;
			}
			if (g_assignIndex >= 0) {
				assignPreview = std::format("{} -> {}", list[g_assignIndex].name, list[g_assignIndex].preset);
			}
			if (BeginCombo("##assignlist", assignPreview.c_str())) {
				for (int i = 0; i < static_cast<int>(list.size()); ++i) {
					const auto& e = list[i];
					const auto label = e.id == 0 ? std::format("{} -> {}  (plugin not loaded)", e.name, e.preset) : std::format("{} -> {}", e.name, e.preset);
					PushID(i);
					if (Selectable(label.c_str(), i == g_assignIndex)) {
						g_assignIndex = i;
					}
					PopID();
				}
				EndCombo();
			}
			SameLine();
			BeginDisabled(g_assignIndex < 0);
			if (Button("Unassign")) {
				Unassign(list[g_assignIndex].key, g_presetMessage);
				g_assignIndex = -1;
			}
			EndDisabled();
			if (auto assigned = AssignedPreset(target)) {
				TextColored(kGreen, "This character uses preset: %s", assigned->c_str());
				TextColored(kGrey, "Slider changes are temporary. Save them to the preset to keep them.");
			}

			if (CollapsingHeader("Save / delete presets")) {
				SetNextItemWidth(-80.0f);
				InputText("##presetname", g_presetName, sizeof(g_presetName));
				SameLine();
				if (Button("Save")) {
					Presets::Save(g_presetName, a_v, g_presetMessage);
					RefreshPresets();
				}
				Tip("Saves these settings (skin, head and hair) as a preset file. It works in every save and for every character.");
				BeginDisabled(g_presetIndex < 0);
				if (Button("Delete selected preset")) {
					Presets::Remove(g_presets[g_presetIndex], g_presetMessage);
					g_presetIndex = -1;
					RefreshPresets();
				}
				EndDisabled();
				SameLine();
				if (Button("Refresh list")) {
					RefreshPresets();
				}
			}
			if (!g_presetMessage.empty()) {
				TextColored(kGrey, "%s", g_presetMessage.c_str());
			}
			return loaded;
		}

		// palette (menu thread only)
		char g_newName[48]{ "My colour" };
		char g_newHex[16]{ "876A62" };
		float g_newColor[3]{ 0x87 / 255.0f, 0x6A / 255.0f, 0x62 / 255.0f };
		char g_renameBuf[48]{};
		std::string g_palMessage;

		// the colour controls of the skin or of the hair
		struct ColourRef
		{
			float* tone;
			float* color;
			bool* exact;
			float* target;
			bool texture;  // texture mode
			bool hair;
			const char* id;
		};

		ColourRef SkinRef(Values& a_v)
		{
			return { &a_v.tone, a_v.color, &a_v.exactColor, a_v.target, a_v.mode == kTextureMode, false, "skin" };
		}

		ColourRef HairRef(Values& a_v)
		{
			return { &a_v.hairTone, a_v.hairColor, &a_v.hairExact, a_v.hairTarget, a_v.mode == kTextureMode, true, "hair" };
		}

		ColourRef HeadRef(Values& a_v)
		{
			return { &a_v.headTone, a_v.headColor, &a_v.headExact, a_v.headTarget, a_v.mode == kTextureMode, false, "head" };
		}

		void UseSwatch(const ColourRef& a_c, const Palette::Swatch& a_s)
		{
			*a_c.tone = a_s.tone;
			std::copy_n(a_s.color, 3, a_c.color);
			if (a_s.hasRgb) {
				std::copy_n(a_s.rgb, 3, a_c.target);
				// skin: exact only in texture mode (shader mode uses tone + colour); hair: both modes
				*a_c.exact = a_c.hair || a_c.texture;
			} else {
				*a_c.exact = false;
			}
		}

		// the current colour as a swatch
		Palette::Swatch CurrentSwatch(const ColourRef& a_c, const char* a_name)
		{
			if (*a_c.exact) {
				return Palette::FromRgb(a_name, a_c.target);
			}
			Palette::Swatch s;
			s.name = a_name;
			s.tone = *a_c.tone;
			std::copy_n(a_c.color, 3, s.color);
			return s;
		}

		bool SwatchButton(const char* a_id, const Palette::Swatch& a_s)
		{
			float rgb[3];
			Palette::Preview(a_s, rgb);
			const bool clicked = ColorButton(a_id, ImVec4(rgb[0], rgb[1], rgb[2], 1.0f), ImGuiColorEditFlags_NoTooltip, ImVec2(30.0f, 30.0f));
			if (IsItemHovered()) {
				SetTooltip("%s", a_s.hasRgb ? std::format("{}  #{}", a_s.name, Palette::Hex(a_s.rgb)).c_str() : a_s.name.c_str());
			}
			return clicked;
		}

		// returns true when a swatch was picked
		bool PaletteSection(const ColourRef& a_v)
		{
			if (!CollapsingHeader(a_v.hair ? "Hair colour palette" : "Colour palette", a_v.hair ? 0 : ImGuiTreeNodeFlags_DefaultOpen)) {
				return false;
			}
			PushID(a_v.id);
			bool picked = false;

			TextColored(kGrey, "My palette  (click = use, right-click = rename / move / remove)");
			const auto mine = Palette::Mine();
			if (mine.empty()) {
				TextColored(kGrey, "Empty. Add colours below.");
			}
			for (std::size_t i = 0; i < mine.size(); ++i) {
				if (i % 8 != 0) {
					SameLine();
				}
				PushID(static_cast<int>(i));
				if (SwatchButton("##mine", mine[i])) {
					UseSwatch(a_v, mine[i]);
					picked = true;
				}
				if (BeginPopupContextItem("##minemenu")) {
					Text("%s", mine[i].name.c_str());
					if (mine[i].hasRgb) {
						SameLine();
						TextColored(kGrey, "#%s", Palette::Hex(mine[i].rgb).c_str());
					}
					SetNextItemWidth(200.0f);
					InputText("##rename", g_renameBuf, sizeof(g_renameBuf));
					SameLine();
					if (SmallButton("Rename") && g_renameBuf[0]) {
						Palette::Rename(i, g_renameBuf, g_palMessage);
						g_renameBuf[0] = 0;
						CloseCurrentPopup();
					}
					if (MenuItem("Move earlier", nullptr, false, i > 0)) {
						Palette::Move(i, -1, g_palMessage);
					}
					if (MenuItem("Move later", nullptr, false, i + 1 < mine.size())) {
						Palette::Move(i, +1, g_palMessage);
					}
					if (MenuItem("Set to the current skin colour")) {
						Palette::Replace(i, CurrentSwatch(a_v, mine[i].name.c_str()), g_palMessage);
					}
					if (MenuItem("Remove")) {
						Palette::Remove(i, g_palMessage);
					}
					EndPopup();
				}
				PopID();
			}

			// add a colour: picker (RGB / HSV / hex) or typed hex
			Spacing();
			Text("Add a colour");
			SetNextItemWidth(-1.0f);
			if (ColorEdit3("##newcolor", g_newColor, ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_PickerHueBar)) {
				std::snprintf(g_newHex, sizeof(g_newHex), "%s", Palette::Hex(g_newColor).c_str());
			}
			Tip("Click the colour square for the full picker with RGB, HSV and Hex, like RaceMenu.");
			Text("Hex");
			SameLine();
			SetNextItemWidth(90.0f);
			if (InputText("##newhex", g_newHex, sizeof(g_newHex))) {
				Palette::ParseHex(g_newHex, g_newColor);
			}
			SameLine();
			Text("Name");
			SameLine();
			SetNextItemWidth(-1.0f);
			InputText("##newname", g_newName, sizeof(g_newName));
			if (Button("Add to palette")) {
				Palette::Add(Palette::FromRgb(g_newName[0] ? g_newName : "Colour", g_newColor), g_palMessage);
			}
			Tip("Adds this colour to your palette (Palette.json). It is there in every save, for every character.");
			SameLine();
			if (Button("Use now")) {
				UseSwatch(a_v, Palette::FromRgb("picked", g_newColor));
				picked = true;
			}
			Tip("Puts this colour on the character without adding it to the palette.");
			SameLine();
			if (Button(a_v.hair ? "Add current hair" : "Add current skin")) {
				Palette::Add(CurrentSwatch(a_v, g_newName[0] ? g_newName : "My colour"), g_palMessage);
			}
			Tip("Adds the character's current colour (exact colour, or tone + colour) to your palette.");
			if (!g_palMessage.empty()) {
				TextColored(kGrey, "%s", g_palMessage.c_str());
			}

			Spacing();
			TextColored(kGrey, a_v.hair ? "Natural hair colours (exact colour)" : "Recommended (sets skin tone + skin colour)");
			const auto& rec = a_v.hair ? Palette::RecommendedHair() : Palette::Recommended();
			for (std::size_t i = 0; i < rec.size(); ++i) {
				if (i % 8 != 0) {
					SameLine();
				}
				if (SwatchButton(std::format("##rec{}", i).c_str(), rec[i])) {
					UseSwatch(a_v, rec[i]);
					picked = true;
				}
			}
			PopID();
			return picked;
		}

		std::string g_lookMessage;

		void MyLookSection(const Target& a_target)
		{
			if (a_target.id != 0x14) {
				return;
			}
			SeparatorText("My look in every save");
			TextColored(kGrey, "Saves the player's current settings and puts them back in every save, also new games.");
			if (Button("For every character I play")) {
				SavePlayerLook(false, g_lookMessage);
			}
			Tip("Saved as preset \"My look\" and assigned to the player. Every save and every character uses it, "
				"unless that character has its own look.");
			SameLine();
			const auto name = PlayerName();
			BeginDisabled(name.empty());
			if (Button(name.empty() ? "Only this character" : std::format("Only {}", name).c_str())) {
				SavePlayerLook(true, g_lookMessage);
			}
			EndDisabled();
			Tip("Saved as preset \"My look - <name>\" for this character only (found by name). Wins over the look for every character.");
			for (auto& e : Assign::List()) {
				if (e.key != "player" && e.key != Assign::PlayerKey(name)) {
					continue;
				}
				PushID(e.key.c_str());
				TextColored(kGreen, "%s -> %s", e.name.c_str(), e.preset.c_str());
				SameLine();
				if (SmallButton("Stop")) {
					Unassign(e.key, g_lookMessage);
				}
				PopID();
			}
			if (!g_lookMessage.empty()) {
				TextColored(kGrey, "%s", g_lookMessage.c_str());
			}
			TextColored(kGrey, "After changing sliders, press the button again to store the new look.");
		}

		float g_radius{ 1000.0f };
		std::chrono::steady_clock::time_point g_nearbyAt{};

		// characters near you: click one to pick it
		void NearbyList()
		{
			const auto now = std::chrono::steady_clock::now();
			if (now - g_nearbyAt > std::chrono::milliseconds(1000)) {
				g_nearbyAt = now;
				RefreshNearby(g_radius);
			}
			Text("Nearby (radius)");
			Tip("Characters within this distance of you. 70 units is about 1 metre.");
			SetNextItemWidth(-1.0f);
			if (SliderFloat("##radius", &g_radius, 50.0f, 10000.0f, "%.0f units", ImGuiSliderFlags_Logarithmic)) {
				g_nearbyAt = {};
			}
			const auto target = GetTarget();
			const auto list = GetNearby();
			if (BeginListBox("##nearby", ImVec2(-1.0f, 160.0f))) {
				for (auto& a : list) {
					PushID(static_cast<int>(a.id));
					std::string label = a.distance > 0.0f ? std::format("{}  ({:.0f} m)", a.name, a.distance / 70.0f) : a.name;
					if (!a.state.empty()) {
						label += "  [" + a.state + "]";
					}
					if (Selectable(label.c_str(), a.id == target.id)) {
						PickId(a.id);
					}
					PopID();
				}
				EndListBox();
			}
		}

		// ---------------------------------------------------------------- shared controls
		// exact colour / tone + colour / palette for skin, head or hair
		bool ColourControls(Values& a_v, const ColourRef& a_c, const char* a_what)
		{
			bool changed = false;
			const bool exactAllowed = a_c.texture || a_c.hair;
			if (exactAllowed) {
				changed |= Checkbox(std::format("Exact colour##{}", a_c.id).c_str(), a_c.exact);
				Tip(a_c.texture ?
						"The mod measures the texture and makes it, as the game draws it, exactly the colour you pick (before light). "
						"Palette colours with a hex code switch this on." :
						"Shader mode: sets the colour close to the picked one (the texture is not measured). Texture mode is exact.");
			}
			if (exactAllowed && *a_c.exact) {
				SetNextItemWidth(-1.0f);
				changed |= ColorEdit3(std::format("##target{}", a_c.id).c_str(), a_c.target, ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_PickerHueBar);
				Tip("Click the square for RGB, HSV and Hex.");
			} else {
				changed |= Slider(std::format("{} tone", a_what).c_str(), std::format("##tone{}", a_c.id).c_str(), a_c.tone, 0.0f, 2.0f,
					"Below 1 darker, above 1 lighter.");
				changed |= ColorRow(std::format("{} colour", a_what).c_str(), std::format("##color{}", a_c.id).c_str(), a_c.color,
					"Multiplies the colour. White = unchanged.");
			}
			if (PaletteSection(a_c)) {
				changed = true;
			}
			(void)a_v;
			return changed;
		}

		bool TextureDetail(float* a_contrast, float* a_saturation, float* a_detail, float* a_detailSize, const char* a_id)
		{
			bool changed = false;
			changed |= Slider("Contrast", std::format("##contrast{}", a_id).c_str(), a_contrast, 0.2f, 3.0f,
				"Above 1 makes the dark parts deeper while light parts stay. Below 1 makes it flatter.");
			changed |= Slider("Saturation", std::format("##saturation{}", a_id).c_str(), a_saturation, 0.0f, 2.0f,
				"0 is grey, 1 is unchanged, above 1 is more colourful.");
			changed |= Slider("Smooth  <-  0  ->  Sharp", std::format("##detail{}", a_id).c_str(), a_detail, -1.0f, 1.0f,
				"Below 0 blurs the texture (softer, fewer spots), above 0 sharpens it (more detail).");
			if (std::fabs(*a_detail) > 0.001f) {
				changed |= Slider("Detail size", std::format("##detailsize{}", a_id).c_str(), a_detailSize, 0.25f, 4.0f,
					"Which details smooth / sharp works on: 1 = small, higher = bigger. Scales with the texture size.");
			}
			return changed;
		}

		// skin source dropdown. a_head: the head's own source ("" = same as the skin, "-" = as it is)
		bool SetCombo(const char* a_label, const char* a_id, char* a_buf, std::size_t a_len, bool a_head)
		{
			static std::vector<SkinSet> sets;
			static bool loaded = false;
			if (!loaded) {
				sets = SkinSets();
				loaded = true;
			}
			const std::string cur(a_buf, strnlen(a_buf, a_len));
			const char* asIs = "(as it is: game / BodyChange / other mods)";
			std::string preview = cur.empty() ? (a_head ? "(same as the skin)" : asIs) : cur == "-" ? asIs : cur;
			for (auto& set : sets) {
				if (set.id == cur) {
					preview = set.name;
				}
			}
			bool changed = false;
			auto put = [&](const std::string& a_value) {
				std::memset(a_buf, 0, a_len);
				std::memcpy(a_buf, a_value.data(), std::min(a_value.size(), a_len - 1));
				changed = true;
			};
			Text("%s", a_label);
			SetNextItemWidth(-60.0f);
			if (BeginCombo(a_id, preview.c_str())) {
				if (a_head && Selectable("(same as the skin)", cur.empty())) {
					put("");
				}
				if (Selectable(asIs, a_head ? cur == "-" : cur.empty())) {
					put(a_head ? "-" : "");
				}
				for (int i = 0; i < static_cast<int>(sets.size()); ++i) {
					PushID(i);
					if (Selectable(sets[i].name.c_str(), sets[i].id == cur)) {
						put(sets[i].id);
					}
					if (IsItemHovered()) {
						SetTooltip("%s", sets[i].id.c_str());
					}
					PopID();
				}
				EndCombo();
			}
			SameLine();
			if (SmallButton(std::format("Scan{}", a_id).c_str())) {
				sets = SkinSets(true);
			}
			Tip("Looks again for skin sets in the skin folders (Troubleshoot tab).");
			if (sets.empty()) {
				TextColored(kGrey, "No skin sets found. Folders are set in the Troubleshoot tab.");
			}
			return changed;
		}

		// ---------------------------------------------------------------- tab: Target
		void TargetTab()
		{
			if (Button("Player")) {
				PickPlayer();
			}
			SameLine();
			if (Button("Console selection")) {
				PickConsole();
			}
			Tip("Open the console (~), click an NPC, close the console, then press this.");

			NearbyList();

			const auto target = GetTarget();
			SeparatorText("Selected");
			if (target.id == 0) {
				TextColored(kGrey, "Nobody selected.");
				return;
			}
			Text("%s", target.name.c_str());
			const auto v = GetValues(target.id);
			TextColored(kGrey, "Mode: %s   Keep: %s", v.mode == kTextureMode ? "texture" : "shader (experimental)", v.keep ? "on" : "off");
			if (auto assigned = AssignedPreset(target)) {
				TextColored(kGreen, "Always uses preset: %s", assigned->c_str());
			}
			if (target.id == 0x14 && RaceMenuOpen()) {
				TextColored(kWarn, "RaceMenu is open: the player is left to RaceMenu.");
			}
			TextColored(kGrey, "Edit this character in the PostPreset tab.");
		}

		// ---------------------------------------------------------------- tab: PostPreset
		int g_part{ 0 };  // 0 skin, 1 head, 2 hair

		void PostPresetTab()
		{
			const auto target = GetTarget();
			if (target.id == 0) {
				TextColored(kGrey, "Pick the player or an NPC in the Target tab first.");
				return;
			}
			Text("Character: %s", target.name.c_str());
			auto v = GetValues(target.id);
			bool changed = false;

			SeparatorText("Preset");
			if (PresetSection(v)) {
				changed = true;
			}

			MyLookSection(target);

			SeparatorText("Edit");
			RadioButton("Skin", &g_part, 0);
			SameLine();
			RadioButton("Head", &g_part, 1);
			SameLine();
			RadioButton("Hair", &g_part, 2);
			Spacing();

			const auto st = GetSettings();
			if (!st.expShaderMode && v.mode == kShaderMode) {
				v.mode = kTextureMode;  // shader mode is switched off in the Troubleshoot tab
			}
			if (g_part == 0) {
				if (st.expShaderMode) {
					changed |= RadioButton("Texture", &v.mode, kTextureMode);
					Tip("Makes a recoloured copy of the skin textures in memory. Can go fully black, keeps makeup, exact colours, "
						"smooth / sharp and the neck seam fix. Takes a moment per change.");
					SameLine();
					changed |= RadioButton("Shader (experimental)", &v.mode, kShaderMode);
					Tip("Changes the skin shader values only. Instant, but limited and the face can turn too dark.");
				}
				if (v.mode == kTextureMode) {
					changed |= SetCombo("Skin source", "##skinset", v.skinSet, sizeof(v.skinSet), false);
					Tip("Which skin textures are recoloured: as they are now, or a skin set folder (like your BodyChange BodySkin folders). "
						"Parts the set has no file for stay as they are.");
				}

				changed |= ColourControls(v, SkinRef(v), "Skin");
				changed |= Slider("Opacity", "##opacity", &v.opacity, 0.0f, 1.0f, "1 = the full new colour, 0 = original.");
				changed |= Checkbox("Include schlong / genitals (futa)", &v.genitals);
				Tip("Also recolour schlong / genital meshes (SOS, TNG, SPS ...), so they match the body.");
				if (v.mode == kTextureMode && CollapsingHeader("Texture (contrast, smooth / sharp)")) {
					changed |= TextureDetail(&v.contrast, &v.saturation, &v.detail, &v.detailSize, "skin");
					changed |= Checkbox("Shine follows smoothness", &v.glossFollows);
					Tip("Smoother skin gets a softer, bigger shine; sharper skin a smaller, crisper one.");
				}
				if (CollapsingHeader("Light on the skin")) {
					changed |= Slider("Subsurface (warm glow)", "##warmth", &v.warmth, 0.0f, 2.0f,
						"How much light glows through the skin. Lower it for deep black skin.");
					changed |= Slider("Rim light", "##rim", &v.rim, 0.0f, 2.0f, "The light edge around the body.");
					changed |= Slider("Gloss", "##gloss", &v.gloss, 0.0f, 3.0f, "Shine on the skin. Lower is more matte.");
					changed |= ColorRow("Gloss colour", "##glosscolor", v.glossColor, "Colour of the shine. White = unchanged.");
					changed |= Slider("Shine size", "##shinesize", &v.shineSize, 0.25f, 3.0f, "Above 1 bigger and softer, below 1 smaller and sharper.");
				}
			} else if (g_part == 1) {
				changed |= Checkbox("Head independent", &v.headIndependent);
				Tip("Off: the head follows the skin, with the colour offset below. On: the head gets its own colour settings.");
				if (v.headIndependent) {
					if (v.mode == kTextureMode) {
						changed |= SetCombo("Head source", "##headset", v.headSet, sizeof(v.headSet), true);
						Tip("The head can use another skin set than the body.");
					}
					changed |= ColourControls(v, HeadRef(v), "Head");
					if (v.mode == kTextureMode && CollapsingHeader("Head texture (contrast, smooth / sharp)")) {
						changed |= TextureDetail(&v.headContrast, &v.headSaturation, &v.headDetail, &v.headDetailSize, "head");
					}
				} else {
					SeparatorText("Head colour offset");
					changed |= Slider("Head tone", "##facetone", &v.faceTone, 0.5f, 1.5f,
						"The whole head against the body: below 1 darker, above 1 lighter.");
					changed |= ColorRow("Head colour", "##facecolor", v.faceColor, "The whole head against the body. White = the same as the body.");
				}
				changed |= Slider("Head gloss", "##headgloss", &v.headGloss, 0.0f, 3.0f,
					"Shine of the head against the body. A shine difference also shows as a line at the neck.");

				if (v.mode == kTextureMode) {
					SeparatorText("Neck seam");
					changed |= Checkbox("Blend head (bottom of the neck)", &v.neckHead);
					Tip("Changes the neck end of the head texture, fading out towards the face.");
					SameLine();
					changed |= Checkbox("Blend body (top of the skin)", &v.neckBody);
					Tip("Changes the neck end of the body texture, fading out towards the shoulders. "
						"With both on, the change is split: the head and the body each go half way.");
					if (v.neckHead || v.neckBody) {
						if (st.expAutoNeck) {
							changed |= Checkbox("Auto neck match (experimental)", &v.neckAuto);
							Tip("Measures the colours on both sides of the real seam (from the meshes) and evens them out. "
								"The sliders below then fine-tune on top of it.");
						}
						changed |= Slider("Neck tone", "##necktone", &v.neckTone, 0.8f, 1.2f,
							"The head's neck against the body: below 1 the head side gets darker (or the body side lighter), above 1 the other way.");
						changed |= Slider("Neck warmth", "##neckwarmth", &v.neckWarmth, -1.0f, 1.0f,
							"The head's neck against the body: below 0 cooler (less red), above 0 warmer.");
						changed |= Slider(st.expMeshSeam ? "Blend width" : "Blend height", "##neckheight", &v.neckHeight, 0.02f, 0.6f,
							st.expMeshSeam ? "How far from the real seam (from the meshes) the blend reaches, in texture size. Small = only the seam." :
											 "How far from the texture edge the blend reaches, as part of the texture's height. Small = only the edge.");
						TextColored(kGrey, st.expMeshSeam ? "Follows the real seam from the meshes." :
															"Blends from the texture edge. For the real seam, switch on \"Neck seam from the meshes\" (Troubleshoot).");
					}
					if (!v.headIndependent) {
						changed |= Checkbox("Match face to body (auto)", &v.autoMatch);
						Tip("Measures body and face as the game draws them and evens out the whole face colour.");
						if (v.autoMatch) {
							changed |= Slider("Match strength", "##matchstrength", &v.matchStrength, 0.0f, 1.0f, "1 = full match.");
						}
					}
					changed |= Checkbox("Recolour makeup too (NPCs)", &v.recolorMakeup);
					Tip("On: the face makeup's colours shift with the skin. Only for NPCs.");
				} else {
					changed |= Checkbox("Face follows body (experimental)", &v.faceFollows);
					Tip("Shader mode: the face uses the body's colour maths. The neck seam fix needs texture mode.");
				}
			} else {
				changed |= Checkbox("Change hair", &v.hair);
				Tip("Hair, brows, beards and wigs that use the game's hair shader.");
				if (v.hair) {
					changed |= Checkbox("Brows follow the hair", &v.browsFollow);
					SameLine();
					changed |= Checkbox("Beard follows the hair", &v.beardFollow);
					changed |= ColourControls(v, HairRef(v), "Hair");
					changed |= Slider("Hair opacity", "##hairopacity", &v.hairOpacity, 0.0f, 1.0f, "1 = the full new hair colour, 0 = original.");
					if (v.mode == kTextureMode && CollapsingHeader("Hair texture (contrast, smooth / sharp)")) {
						changed |= TextureDetail(&v.hairContrast, &v.hairSaturation, &v.hairDetail, &v.hairDetailSize, "hair");
					}
					if (CollapsingHeader("Light on the hair")) {
						changed |= Slider("Hair gloss", "##hairgloss", &v.hairGloss, 0.0f, 3.0f, "Shine on the hair.");
						changed |= ColorRow("Hair gloss colour", "##hairglosscolor", v.hairGlossColor, "Colour of the shine.");
						changed |= Slider("Hair shine size", "##hairshinesize", &v.hairShineSize, 0.25f, 3.0f, "Bigger and softer, or smaller and sharper.");
					}
				}
			}

			if (changed) {
				SetValues(target.id, v);
				if (g_live) {
					Apply();
				}
			}

			Separator();
			if (Button("Apply")) {
				Tex::ClearError();
				Apply(kAllParts);
			}
			Tip("Skin, head and hair.");
			SameLine();
			const char* partLabel = g_part == 0 ? "Apply skin only" : g_part == 1 ? "Apply head only" : "Apply hair only";
			if (Button(partLabel)) {
				Tex::ClearError();
				Apply(g_part == 0 ? kBody : g_part == 1 ? kFace : kHair);
			}
			SameLine();
			if (Button("Reset")) {
				Reset();
			}
			Tip("Original skin and hair back, and this character is no longer remembered.");
			if (Checkbox("Keep (remember in this save)", &v.keep)) {
				SetValues(target.id, v);
			}
			Tip("Stores this character's settings in your save. They come back after loading, cell changes and armor changes.");
			SameLine();
			Checkbox("Live preview", &g_live);
			Tip("Apply while you move a slider. In texture mode it follows a moment later.");

			TextWrapped("%s", Status().c_str());
			if (const int n = Tex::Pending(); n > 0) {
				TextColored(kGrey, "Making textures... (%d)", n);
			}
		}

		// ---------------------------------------------------------------- tab: Troubleshoot
		int g_setCount{ -1 };

		void TroubleshootTab()
		{
			if (FMSkinToneLoaded()) {
				PushStyleColor(ImGuiCol_Text, kWarn);
				TextWrapped("FM-SkinTone is installed too. Both recolour the same skin: disable one of them.");
				PopStyleColor();
			}
			SeparatorText("Status");
			TextWrapped("%s", Status().c_str());
			TextColored(kGrey, "Free texture slots: %d   Textures being made: %d", Tex::FreeSlots(), Tex::Pending());
			if (const auto err = Tex::LastError(); !err.empty()) {
				PushStyleColor(ImGuiCol_Text, kWarn);
				TextWrapped("%s", err.c_str());
				PopStyleColor();
				if (SmallButton("Clear message")) {
					Tex::ClearError();
				}
			}
			TextColored(kGrey, "Log: Documents\\My Games\\Skyrim Special Edition\\SKSE\\FMPostRacemenu.log");

			auto st = GetSettings();
			bool stChanged = false;
			SeparatorText("FMPostRacemenu wins over");
			bool winRaceMenu = !st.raceMenuTakesOver;
			if (Checkbox("RaceMenu", &winRaceMenu)) {
				st.raceMenuTakesOver = !winRaceMenu;
				stChanged = true;
			}
			Tip("Off (default): when RaceMenu (showracemenu) opens, the player gets the original colours back and the player's settings "
				"here are reset; this mod then leaves the player alone in this save until you apply something here again.\n"
				"On: the player gets this mod's look back as soon as RaceMenu closes.\n"
				"Either way the mod never changes the player while RaceMenu is open.");
			stChanged |= Checkbox("Texture-changing mods", &st.winTextureMods);
			Tip("On (default): when another mod puts another skin texture on a character (skin swaps, transformations, overlays), "
				"this mod recolours that texture, or puts the chosen skin set back.\n"
				"Off: that part is left to the other mod until you apply again.");
			stChanged |= Checkbox("Custom follower skins", &st.winCustomSkins);
			Tip("Off (default): followers and NPCs with their own skin (their own skin armor, or textures outside actors\\character) "
				"keep their own textures; they are only recoloured.\nOn: a chosen skin set replaces their textures too.");

			SeparatorText("Experimental");
			stChanged |= Checkbox("Shader mode", &st.expShaderMode);
			Tip("Shows the shader mode choice for skin and head. Instant, but limited, and the face can turn too dark.");
			stChanged |= Checkbox("Neck seam from the meshes", &st.expMeshSeam);
			Tip("The neck blend follows the real seam between head and body (read from the meshes) instead of the texture edge.");
			stChanged |= Checkbox("Auto neck match", &st.expAutoNeck);
			Tip("Shows \"Auto neck match\" in the Head settings: measures both sides of the real seam and evens them out.");
			stChanged |= Checkbox("Skin sets bring their maps", &st.expFullSet);
			Tip("A skin set also replaces the normal (_msn), specular (_s) and subsurface (_sk) maps and the face detail map, "
				"when the set has them. Each map uses a texture slot.");

			SeparatorText("Skin set folders");
			static char roots[512]{};
			static bool rootsLoaded = false;
			if (!rootsLoaded) {
				std::snprintf(roots, sizeof(roots), "%s", st.skinRoots.c_str());
				rootsLoaded = true;
			}
			SetNextItemWidth(-60.0f);
			InputText("##roots", roots, sizeof(roots));
			Tip("Folders (relative to Data, separated by ;) searched for skin sets: every folder with femalebody_1.dds, malebody_1.dds, "
				"femalehead.dds or malehead.dds is a set. With MO2, a mod's BodySkin folder is Data\\BodySkin.");
			SameLine();
			if (SmallButton("Save##roots")) {
				st.skinRoots = roots;
				stChanged = true;
			}
			if (SmallButton("Scan for skin sets")) {
				g_setCount = static_cast<int>(SkinSets(true).size());
			}
			if (g_setCount >= 0) {
				SameLine();
				TextColored(kGrey, "%d skin sets found", g_setCount);
			}
			if (stChanged) {
				SetSettings(st);
			}
			bool autoRefresh = GetAutoRefresh();
			if (Checkbox("Auto refresh skins", &autoRefresh)) {
				SetAutoRefresh(autoRefresh);
			}
			Tip("Every 1.5 s, and right after clothes changes and OStim scene events, the mod puts its colours back when the game rebuilt a character.");

			SeparatorText("Repair");
			const auto target = GetTarget();
			BeginDisabled(target.id == 0);
			if (Button("Re-apply this character")) {
				Tex::ClearError();
				Apply(kAllParts);
			}
			SameLine();
			if (Button("Reset this character")) {
				Reset();
			}
			EndDisabled();
			Tip("Original skin and hair back, and the character is no longer remembered.");
		}

		void __stdcall Render()
		{
			if (RaceMenuOpen()) {
				TextColored(kWarn, "RaceMenu is open: the player is left to RaceMenu.");
			}
			if (BeginTabBar("##fmpr")) {
				if (BeginTabItem("Target")) {
					TargetTab();
					EndTabItem();
				}
				if (BeginTabItem("PostPreset")) {
					PostPresetTab();
					EndTabItem();
				}
				if (BeginTabItem("Troubleshoot")) {
					TroubleshootTab();
					EndTabItem();
				}
				EndTabBar();
			}
		}
	}

	void Register()
	{
		if (!SKSEMenuFramework::IsInstalled()) {
			logger::warn("SKSE Menu Framework is not installed: no menu");
			return;
		}
		SKSEMenuFramework::SetSection("FMPostRacemenu");
		SKSEMenuFramework::AddSectionItem("Skin & Hair", Render);
		logger::info("Menu registered");
	}
}
