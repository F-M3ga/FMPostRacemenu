#include "UI.h"
#include "Presets.h"
#include "SkinTone.h"
#include "TextureMode.h"
#include "Assign.h"
#include "Palette.h"
#include "ScreenProbe.h"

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

		// a swatch works with whatever is chosen: Exact colour on = the skin gets the swatch's colour,
		// off = tone + colour (filter) that give the swatch's colour on an average skin texture
		void UseSwatch(const ColourRef& a_c, const Palette::Swatch& a_s)
		{
			const bool exact = *a_c.exact && (a_c.hair || a_c.texture);
			if (exact) {
				float rgb[3];
				if (a_s.hasRgb) {
					std::copy_n(a_s.rgb, 3, rgb);
				} else {
					Palette::Preview(a_s, rgb);
				}
				std::copy_n(rgb, 3, a_c.target);
			} else {
				*a_c.tone = a_s.tone;
				std::copy_n(a_s.color, 3, a_c.color);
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

		// a recommended swatch as it is used: in texture mode (and for hair) the colour it shows, as an exact colour,
		// so every swatch in the block works the same way
		Palette::Swatch AsUsed(const ColourRef& a_c, const Palette::Swatch& a_s)
		{
			if (a_s.hasRgb || !(a_c.texture || a_c.hair)) {
				return a_s;
			}
			float rgb[3];
			Palette::Preview(a_s, rgb);
			return Palette::FromRgb(a_s.name, rgb);
		}

		// returns true when a swatch was picked
		bool PaletteSection(const ColourRef& a_v)
		{
			if (!CollapsingHeader(a_v.hair ? "Hair colours" : "Colours", ImGuiTreeNodeFlags_DefaultOpen)) {
				return false;
			}
			PushID(a_v.id);
			bool picked = false;

			// recommended first
			TextColored(kGrey, a_v.hair ? "Natural hair colours  (right-click = add to favourites)" : "Recommended  (right-click = add to favourites)");
			const auto& rec = a_v.hair ? Palette::RecommendedHair() : Palette::Recommended();
			for (std::size_t i = 0; i < rec.size(); ++i) {
				if (i % 8 != 0) {
					SameLine();
				}
				PushID(static_cast<int>(1000 + i));
				const auto sw = AsUsed(a_v, rec[i]);
				if (SwatchButton("##rec", sw)) {
					UseSwatch(a_v, rec[i]);
					picked = true;
				}
				if (BeginPopupContextItem("##recmenu")) {
					Text("%s", sw.name.c_str());
					if (sw.hasRgb) {
						SameLine();
						TextColored(kGrey, "#%s", Palette::Hex(sw.rgb).c_str());
					}
					if (MenuItem("Add to favourites")) {
						Palette::Add(sw, g_palMessage);
					}
					EndPopup();
				}
				PopID();
			}

			// your favourites right under it
			TextColored(kGrey, "Favourites  (click = use, right-click = rename / move / remove)");
			const auto mine = Palette::Mine();
			if (mine.empty()) {
				TextColored(kGrey, "None yet: right-click a colour above, or use \"Add a colour\" below.");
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
					if (MenuItem(a_v.hair ? "Set to the current hair colour" : "Set to the current skin colour")) {
						Palette::Replace(i, CurrentSwatch(a_v, mine[i].name.c_str()), g_palMessage);
					}
					if (MenuItem("Remove")) {
						Palette::Remove(i, g_palMessage);
					}
					EndPopup();
				}
				PopID();
			}
			if (!g_palMessage.empty()) {
				TextColored(kGrey, "%s", g_palMessage.c_str());
			}

			// add a colour: folded away until needed
			if (CollapsingHeader("Add a colour")) {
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
				if (Button("Add to favourites")) {
					Palette::Add(Palette::FromRgb(g_newName[0] ? g_newName : "Colour", g_newColor), g_palMessage);
				}
				Tip("Adds this colour to your favourites (Palette.json). They are there in every save, for every character.");
				SameLine();
				if (Button("Use now")) {
					UseSwatch(a_v, Palette::FromRgb("picked", g_newColor));
					picked = true;
				}
				Tip("Puts this colour on the character without adding it to the favourites.");
				SameLine();
				if (Button(a_v.hair ? "Add current hair" : "Add current skin")) {
					Palette::Add(CurrentSwatch(a_v, g_newName[0] ? g_newName : "My colour"), g_palMessage);
				}
				Tip("Adds the character's current colour to your favourites.");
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
						"On: the R G B below is the colour it gets (the mod measures the texture; colour before light).\n"
						"Off: the R G B below is a filter over the texture (white = unchanged), with Tone for lighter / darker.\n"
						"The colours below work both ways." :
						"Shader mode: sets the colour close to the picked one (the texture is not measured). Texture mode is exact.");
			}
			// one R G B row: the colour it gets (exact) or the filter (normal)
			const bool exact = exactAllowed && *a_c.exact;
			Text("%s", exact ? std::format("{} colour (the colour it gets)", a_what).c_str() :
			                   std::format("{} colour (filter over the texture, white = unchanged)", a_what).c_str());
			SetNextItemWidth(exact ? -1.0f : -80.0f);
			changed |= ColorEdit3(std::format("##rgb{}", a_c.id).c_str(), exact ? a_c.target : a_c.color,
				ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_PickerHueBar);
			Tip("Drag or double-click R, G or B to type a value; click the square for RGB, HSV and Hex.");
			if (!exact) {
				SameLine();
				PushID(a_c.id);
				if (Button("White")) {
					a_c.color[0] = a_c.color[1] = a_c.color[2] = 1.0f;
					changed = true;
				}
				PopID();
				Tip("Back to no colour change.");
				changed |= Slider(std::format("{} tone", a_what).c_str(), std::format("##tone{}", a_c.id).c_str(), a_c.tone, 0.0f, 2.0f,
					"Below 1 darker, above 1 lighter.");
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

		// head texture by path
		char g_headFileEdit[260]{};
		RE::FormID g_headFileFor{ 0 };

		bool HeadFileRow(Values& a_v)
		{
			const auto target = GetTarget();
			if (g_headFileFor != target.id) {
				std::snprintf(g_headFileEdit, sizeof(g_headFileEdit), "%s", a_v.headFile);
				g_headFileFor = target.id;
			}
			bool changed = false;
			Text("Head texture file");
			SetNextItemWidth(-130.0f);
			InputText("##headfile", g_headFileEdit, sizeof(g_headFileEdit));
			Tip("Optional: the head's colour texture by path. Relative to Data (textures\\actors\\character\\female\\femalehead.dds) "
				"or a full path (S:\\...\\femalehead.dds). It wins over the head source and Body Change NG's head. Empty = not used.");
			SameLine();
			if (SmallButton("Use##headfile")) {
				std::string p = g_headFileEdit;
				while (!p.empty() && (p.back() == ' ' || p.back() == '"')) {
					p.pop_back();
				}
				while (!p.empty() && (p.front() == ' ' || p.front() == '"')) {
					p.erase(0, 1);
				}
				std::ranges::replace(p, '/', '\\');
				std::snprintf(a_v.headFile, sizeof(a_v.headFile), "%s", p.c_str());
				std::snprintf(g_headFileEdit, sizeof(g_headFileEdit), "%s", p.c_str());
				changed = true;
			}
			SameLine();
			if (SmallButton("Clear##headfile")) {
				a_v.headFile[0] = '\0';
				g_headFileEdit[0] = '\0';
				changed = true;
			}
			if (a_v.headFile[0]) {
				const std::string f = a_v.headFile;
				const bool full = f.size() > 2 && f[1] == ':';
				std::error_code ec;
				const bool found = full ? std::filesystem::is_regular_file(f, ec) : Tex::LooseFileExists(f);
				TextColored(found ? kGreen : kWarn, found ? "Head texture found." :
				                                    "Not found as a loose file (it can still be in a BSA archive).");
			}
			return changed;
		}

		// ---------------------------------------------------------------- neck seam tab
		// fine slider with - / + buttons (0.5 % steps)
		// << / >> = 5 %, - / + = 0.5 %; the slider is logarithmic so 0.5 and 2 are the same distance from 1
		bool Fine(const char* a_label, const char* a_id, float* a_v, float a_lo, float a_hi, const char* a_tip, float a_step = 0.005f)
		{
			bool changed = false;
			Text("%s", a_label);
			PushID(a_id);
			if (SmallButton("<<")) {
				*a_v = std::max(a_lo, *a_v - a_step * 10.0f);
				changed = true;
			}
			SameLine();
			if (SmallButton("-")) {
				*a_v = std::max(a_lo, *a_v - a_step);
				changed = true;
			}
			SameLine();
			SetNextItemWidth(-95.0f);
			changed |= SliderFloat("##v", a_v, a_lo, a_hi, "%.3f", a_lo > 0.0f ? ImGuiSliderFlags_Logarithmic : 0);
			SameLine();
			if (SmallButton("+")) {
				*a_v = std::min(a_hi, *a_v + a_step);
				changed = true;
			}
			SameLine();
			if (SmallButton(">>")) {
				*a_v = std::min(a_hi, *a_v + a_step * 10.0f);
				changed = true;
			}
			SameLine();
			if (SmallButton("1")) {
				*a_v = std::clamp(1.0f, a_lo, a_hi);
				changed = true;
			}
			PopID();
			Tip(a_tip);
			return changed;
		}

		// screen picker: 0 = neck (head side), 1 = body
		struct Point
		{
			bool set{ false };
			float x{ 0 }, y{ 0 };
		};
		Point g_points[2];
		struct Calib
		{
			Point pt;
			bool active{ false };
			RE::FormID id{ 0 };
			int step{ 0 };
			int phase{ 0 };  // 0 measure, 1 wait
			int wait{ 0 };
			bool requested{ false };
			int got{ 0 };
			int gap{ 0 };
			double sum[3]{};
			float seen[3]{};
			bool have{ false };
			float lastSeen[3]{};
			float expected[3]{ 1, 1, 1 };
			int deaf{ 0 };
			float undo[3]{ 1, 1, 1 };
			bool canUndo{ false };
			std::string msg;
		};
		Calib g_cal[2];
		int g_calRunning{ -1 };
		int g_picking{ -1 };
		SKSEMenuFramework::Model::WindowInterface* g_pickWindow{ nullptr };
		float g_seen[2][3]{};
		bool g_haveSeen[2]{};
		std::uint64_t g_requestFrame{ 0 };
		std::uint64_t g_tick{ 0 };
		std::string g_matchMessage;

		struct MatchRun
		{
			bool active{ false };
			int step{ 0 };
			int phase{ 0 };  // 0 measure, 1 wait for the new texture
			bool requested{ false };
			int wait{ 0 };
			RE::FormID id{ 0 };
			// for the response check and undo
			float startColor[3]{ 1, 1, 1 };
			float lastNeck[3]{};
			float expected[3]{ 1, 1, 1 };  // how the neck should change after the last step
			int deaf{ 0 };                 // steps in a row where the neck did not follow
		};
		MatchRun g_match;
		constexpr int kMaxSteps = 16;
		constexpr int kSamples = 6;  // readings per measurement, averaged (hair, breathing and idles move)

		// averaged measurement of both spots
		struct Avg
		{
			bool active{ false };
			int got{ 0 };
			double sum[2][3]{};
			float lo[2]{ 9, 9 }, hi[2]{ 0, 0 };  // brightness spread, to see movement
			int gap{ 0 };
		};
		Avg g_avg;
		float g_spread{ 0.0f };
		bool g_haveUndo{ false };
		float g_undoColor[3]{ 1, 1, 1 };
		RE::FormID g_undoId{ 0 };

		void Measure();

		void StartAverage()
		{
			g_avg = Avg{};
			g_avg.active = true;
			Measure();
		}

		// true when an averaged measurement just finished
		bool TickAverage()
		{
			if (!g_avg.active || Probe::Pending()) {
				return false;
			}
			if (g_avg.gap > 0) {
				if (--g_avg.gap == 0) {
					Measure();
				}
				return false;
			}
			float rgb[2][3];
			if (!Probe::Result(0, rgb[0]) || !Probe::Result(1, rgb[1])) {
				g_avg.active = false;
				g_haveSeen[0] = g_haveSeen[1] = false;
				return true;
			}
			for (int i = 0; i < 2; ++i) {
				for (int c = 0; c < 3; ++c) {
					g_avg.sum[i][c] += rgb[i][c];
				}
				const float l = 0.3f * rgb[i][0] + 0.59f * rgb[i][1] + 0.11f * rgb[i][2];
				g_avg.lo[i] = std::min(g_avg.lo[i], l);
				g_avg.hi[i] = std::max(g_avg.hi[i], l);
			}
			if (++g_avg.got < kSamples) {
				g_avg.gap = 3;  // a few frames apart
				return false;
			}
			g_avg.active = false;
			g_spread = 0.0f;
			for (int i = 0; i < 2; ++i) {
				for (int c = 0; c < 3; ++c) {
					g_seen[i][c] = static_cast<float>(g_avg.sum[i][c] / kSamples);
				}
				g_haveSeen[i] = true;
				g_spread = std::max(g_spread, (g_avg.hi[i] - g_avg.lo[i]) / std::max(g_avg.hi[i], 0.01f));
			}
			return true;
		}

		void Measure()
		{
			for (int i = 0; i < 2; ++i) {
				if (g_points[i].set) {
					Probe::Request(i, g_points[i].x, g_points[i].y);
				}
			}
			g_requestFrame = g_tick;
		}

		// both spots read since the last request?
		bool Measured()
		{
			for (int i = 0; i < 2; ++i) {
				std::uint64_t f = 0;
				float rgb[3];
				if (!Probe::Result(i, rgb, &f) || f == 0) {
					return false;
				}
			}
			return !Probe::Pending();
		}

		void ReadSeen()
		{
			for (int i = 0; i < 2; ++i) {
				g_haveSeen[i] = Probe::Result(i, g_seen[i]);
			}
		}

		float Diff()
		{
			float d = 0;
			for (int c = 0; c < 3; ++c) {
				const float a = std::max(g_seen[0][c], 0.002f);
				d = std::max(d, std::fabs(g_seen[1][c] / a - 1.0f));
			}
			return d;
		}

		void StartPick(int a_which)
		{
			if (!g_pickWindow) {
				g_matchMessage = "The picker window is not available (SKSE Menu Framework too old?).";
				return;
			}
			g_picking = a_which;
			g_match.active = false;
			if (auto main = SKSEMenuFramework::GetMainWindow()) {
				main->IsOpen = false;
			}
			g_pickWindow->IsOpen = true;
		}

		void EndPick()
		{
			g_picking = -1;
			if (g_pickWindow) {
				g_pickWindow->IsOpen = false;
			}
			if (auto main = SKSEMenuFramework::GetMainWindow()) {
				main->IsOpen = true;
			}
		}

		void __stdcall RenderPick()
		{
			auto io = GetIO();
			Probe::Tick(io->DisplaySize.x, io->DisplaySize.y);
			if (g_picking < 0) {
				EndPick();
				return;
			}
			SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
			SetNextWindowSize(io->DisplaySize, ImGuiCond_Always);
			SetNextWindowBgAlpha(0.0f);
			Begin("##fmprpick", nullptr,
				ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove);
			TextColored(kWarn, g_picking == 0 ? "Click on the NECK, just ABOVE the seam (head side)." :
			                   g_picking == 1 ? "Click on the BODY, just BELOW the seam." :
			                   g_picking == 2 ? "Click on bare SKIN in normal light (no shadow, clothes or hair)." :
			                                    "Click on the HAIR, on a part in normal light.");
			TextColored(kGrey, "Right click or Esc cancels. Pick two spots close together, in the same light.");
			const auto m = GetMousePos();
			if (auto dl = GetForegroundDrawList()) {
				ImDrawListManager::AddCircle(dl, m, 9.0f, 0xFF00FFFF, 24, 2.0f);
				ImDrawListManager::AddCircle(dl, m, 2.0f, 0xFF00FFFF, 8, 2.0f);
				if (g_picking >= 2 && g_cal[g_picking - 2].pt.set) {
					ImDrawListManager::AddCircle(dl, ImVec2(g_cal[g_picking - 2].pt.x, g_cal[g_picking - 2].pt.y), 6.0f, 0xFFFF80FF, 16, 2.0f);
				}
				for (int i = 0; i < 2 && g_picking < 2; ++i) {
					if (g_points[i].set) {
						ImDrawListManager::AddCircle(dl, ImVec2(g_points[i].x, g_points[i].y), 6.0f, i == 0 ? 0xFF4080FF : 0xFF40FF40, 16, 2.0f);
					}
				}
			}
			if (IsMouseClicked(0) && g_picking >= 2) {
				auto& c = g_cal[g_picking - 2];
				c.pt = { true, m.x, m.y };
				c.msg.clear();
				EndPick();
			} else if (IsMouseClicked(0)) {
				g_points[g_picking] = { true, m.x, m.y };
				g_haveSeen[g_picking] = false;
				if (g_points[0].set && g_points[1].set) {
					StartAverage();
				} else {
					Probe::Request(g_picking, m.x, m.y);
				}
				g_matchMessage.clear();
				EndPick();
			} else if (IsMouseClicked(1) || IsKeyPressed(ImGuiKey_Escape, false)) {
				EndPick();
			}
			End();
		}

		void UndoMatch(const char* a_why)
		{
			if (!g_haveUndo) {
				return;
			}
			auto v = GetValues(g_undoId);
			std::copy_n(g_undoColor, 3, v.seamColor);
			SetValues(g_undoId, v);
			Apply(kAllParts);
			logger::info("Screen match undone: {}", a_why);
		}

		// one step of the closed loop: measure what the player sees, nudge the head, wait, again
		void MatchTick()
		{
			const bool measured = TickAverage();
			if (!g_match.active) {
				return;
			}
			const auto target = GetTarget();
			if (target.id != g_match.id) {
				g_match.active = false;
				g_matchMessage = "Stopped: another character was selected.";
				return;
			}
			if (g_match.phase == 1) {
				if (++g_match.wait >= 12 && Tex::Pending() == 0) {
					g_match.phase = 0;
					g_match.requested = false;
				}
				return;
			}
			if (!g_match.requested) {
				StartAverage();
				g_match.requested = true;
				return;
			}
			if (!measured) {
				return;
			}
			if (!Probe::LastError().empty() || !g_haveSeen[0] || !g_haveSeen[1]) {
				g_match.active = false;
				g_matchMessage = "Stopped: " + (Probe::LastError().empty() ? std::string("the screen could not be read.") : Probe::LastError());
				return;
			}
			auto v = GetValues(target.id);

			// did the neck follow the last change? if not, the neck spot is not on the head (or something else
			// overrides the head), and pushing further only makes it worse
			if (g_match.step > 0) {
				float follow = 0.0f, want = 0.0f;
				for (int c = 0; c < 3; ++c) {
					const float got = std::log(std::max(g_seen[0][c], 0.002f) / std::max(g_match.lastNeck[c], 0.002f));
					const float exp = std::log(g_match.expected[c]);
					follow += got * exp;
					want += exp * exp;
				}
				if (want > 0.0004f && follow < 0.3f * want) {
					g_match.deaf++;
				} else {
					g_match.deaf = 0;
				}
				if (g_match.deaf >= 2) {
					g_match.active = false;
					UndoMatch("the neck spot did not follow");
					g_matchMessage = "Stopped and undone: the neck spot does not change when the head changes. Pick the neck spot a bit higher "
					                 "(clearly on the head, not on the body), and keep hair out of the spots.";
					return;
				}
			}

			const float diff = Diff();
			const float goal = std::max(0.012f, g_spread * 0.5f);
			if (diff < goal) {
				g_match.active = false;
				g_matchMessage = std::format("Matched in {} step(s): difference {:.1f} %.", g_match.step, diff * 100.0f);
				logger::info("Screen match done: {:.1f} % after {} steps, head colour {:.3f} {:.3f} {:.3f}", diff * 100.0f, g_match.step,
					v.seamColor[0], v.seamColor[1], v.seamColor[2]);
				return;
			}
			if (g_match.step >= kMaxSteps) {
				g_match.active = false;
				g_matchMessage = std::format("Stopped after {} steps: difference still {:.1f} %. \"Undo match\" puts the values back.", g_match.step, diff * 100.0f);
				return;
			}
			std::copy_n(g_seen[0], 3, g_match.lastNeck);
			bool limited = false;
			for (int c = 0; c < 3; ++c) {
				const float r = std::clamp(g_seen[1][c] / std::max(g_seen[0][c], 0.002f), 0.7f, 1.4f);
				const float step = std::pow(r, 0.7f);
				const float next = std::clamp(v.seamColor[c] * step, 0.25f, 4.0f);
				limited |= next != v.seamColor[c] * step;
				g_match.expected[c] = next / std::max(v.seamColor[c], 0.001f);
				v.seamColor[c] = next;
			}
			v.seamStrength = 1.0f;
			SetValues(target.id, v);
			Apply(kAllParts);
			g_match.step++;
			g_match.phase = 1;
			g_match.wait = 0;
			g_matchMessage = std::format("Step {}: difference {:.1f} %{}{}", g_match.step, diff * 100.0f, limited ? " (at the limit)" : "",
				g_spread > 0.04f ? " - the spots move, hold still" : "");
			logger::info("Screen match step {}: neck {:.3f} {:.3f} {:.3f}, body {:.3f} {:.3f} {:.3f} (movement {:.1f} %), head colour now {:.3f} {:.3f} {:.3f}",
				g_match.step, g_seen[0][0], g_seen[0][1], g_seen[0][2], g_seen[1][0], g_seen[1][1], g_seen[1][2], g_spread * 100.0f,
				v.seamColor[0], v.seamColor[1], v.seamColor[2]);
		}

		// ---------------------------------------------------------------- exact colour on screen (experimental)
		// 0 = skin, 1 = hair. Pick a spot; the mod nudges a multiplier on top of the exact colour until the spot
		// shows the picked colour on screen (after light and post-processing).

		float* CalTarget(Values& a_v, int a_which) { return a_which == 0 ? a_v.target : a_v.hairTarget; }
		float* CalMult(Values& a_v, int a_which) { return a_which == 0 ? a_v.screenSkin : a_v.screenHair; }

		void CalMeasure(Calib& a_c)
		{
			a_c.got = 0;
			a_c.gap = 0;
			std::fill_n(a_c.sum, 3, 0.0);
			Probe::Request(2, a_c.pt.x, a_c.pt.y);
		}

		// true when an averaged reading of the spot just finished
		bool CalAverage(Calib& a_c)
		{
			if (Probe::Pending()) {
				return false;
			}
			if (a_c.gap > 0) {
				if (--a_c.gap == 0) {
					Probe::Request(2, a_c.pt.x, a_c.pt.y);
				}
				return false;
			}
			float rgb[3];
			if (!Probe::Result(2, rgb)) {
				return true;  // failed: have stays false
			}
			for (int k = 0; k < 3; ++k) {
				a_c.sum[k] += rgb[k];
			}
			if (++a_c.got < kSamples) {
				a_c.gap = 3;
				return false;
			}
			for (int k = 0; k < 3; ++k) {
				a_c.seen[k] = static_cast<float>(a_c.sum[k] / kSamples);
			}
			a_c.have = true;
			return true;
		}

		void CalUndo(int a_which)
		{
			auto& c = g_cal[a_which];
			auto v = GetValues(c.id);
			std::copy_n(c.undo, 3, CalMult(v, a_which));
			SetValues(c.id, v);
			Apply(kAllParts);
		}

		void CalTick()
		{
			if (g_calRunning < 0) {
				return;
			}
			const int which = g_calRunning;
			auto& c = g_cal[which];
			if (c.phase == 1) {
				if (++c.wait >= 12 && Tex::Pending() == 0) {
					c.phase = 0;
					c.requested = false;
				}
				return;
			}
			if (!c.requested) {
				c.have = false;
				CalMeasure(c);
				c.requested = true;
				return;
			}
			if (!CalAverage(c)) {
				return;
			}
			auto stop = [&](std::string a_msg) {
				c.active = false;
				g_calRunning = -1;
				c.msg = std::move(a_msg);
			};
			if (!c.have) {
				stop("Stopped: " + (Probe::LastError().empty() ? std::string("the screen could not be read.") : Probe::LastError()));
				return;
			}
			if (GetTarget().id != c.id) {
				stop("Stopped: another character was selected.");
				return;
			}
			auto v = GetValues(c.id);
			const float* target = CalTarget(v, which);
			float* mult = CalMult(v, which);
			if (c.step > 0) {
				float follow = 0.0f, want = 0.0f;
				for (int k = 0; k < 3; ++k) {
					const float got = std::log(std::max(c.seen[k], 0.002f) / std::max(c.lastSeen[k], 0.002f));
					const float e = std::log(c.expected[k]);
					follow += got * e;
					want += e * e;
				}
				c.deaf = (want > 0.0004f && follow < 0.3f * want) ? c.deaf + 1 : 0;
				if (c.deaf >= 2) {
					CalUndo(which);
					stop(which == 0 ? "Stopped and undone: the spot does not change with the skin. Pick a spot clearly on bare skin (no clothes, hair or shadow)." :
					                  "Stopped and undone: the spot does not change with the hair. Pick a spot clearly on the hair.");
					return;
				}
			}
			float diff = 0.0f;
			for (int k = 0; k < 3; ++k) {
				diff = std::max(diff, std::fabs(c.seen[k] / std::max(target[k], 0.004f) - 1.0f));
			}
			if (diff < 0.02f) {
				stop(std::format("On screen now: {:.0f} {:.0f} {:.0f} ({:.1f} % from the picked colour, {} step(s)).", c.seen[0] * 255, c.seen[1] * 255,
					c.seen[2] * 255, diff * 100.0f, c.step));
				logger::info("Screen exact {} done in {} steps: x {:.3f} {:.3f} {:.3f}", which == 0 ? "skin" : "hair", c.step, mult[0], mult[1], mult[2]);
				return;
			}
			if (c.step >= kMaxSteps) {
				stop(std::format("Stopped after {} steps: still {:.1f} % off (the light may be too strong or too dark there). \"Undo\" puts it back.", c.step, diff * 100.0f));
				return;
			}
			std::copy_n(c.seen, 3, c.lastSeen);
			for (int k = 0; k < 3; ++k) {
				const float r = std::clamp(target[k] / std::max(c.seen[k], 0.002f), 0.6f, 1.7f);
				const float next = std::clamp(mult[k] * std::pow(r, 0.7f), 0.25f, 4.0f);
				c.expected[k] = next / std::max(mult[k], 0.001f);
				mult[k] = next;
			}
			SetValues(c.id, v);
			Apply(kAllParts);
			c.step++;
			c.phase = 1;
			c.wait = 0;
			c.msg = std::format("Step {}: on screen {:.0f} {:.0f} {:.0f}, {:.1f} % off", c.step, c.seen[0] * 255, c.seen[1] * 255, c.seen[2] * 255, diff * 100.0f);
			logger::info("Screen exact {} step {}: seen {:.3f} {:.3f} {:.3f}, target {:.3f} {:.3f} {:.3f}, multiplier now {:.3f} {:.3f} {:.3f}",
				which == 0 ? "skin" : "hair", c.step, c.seen[0], c.seen[1], c.seen[2], target[0], target[1], target[2], mult[0], mult[1], mult[2]);
		}

		// the row under "Exact colour" (skin or hair)
		bool CalibrateRow(Values& a_v, int a_which)
		{
			const auto st = GetSettings();
			const bool exact = a_which == 0 ? a_v.exactColor : a_v.hairExact;
			if (!st.expScreenExact || !exact || a_v.mode != kTextureMode) {
				return false;
			}
			auto& c = g_cal[a_which];
			const auto target = GetTarget();
			bool changed = false;
			PushID(a_which == 0 ? "calskin" : "calhair");
			Text("Exact on screen (experimental)");
			Tip("The exact colour is the colour before light. This makes a spot on screen show the picked colour, after light, "
				"subsurface, gloss and Open Shaders / ENB. Pick a spot in normal light; the result fits that kind of light best.");
			if (Button(c.pt.set ? "Pick spot again" : (a_which == 0 ? "Pick a skin spot" : "Pick a hair spot"))) {
				StartPick(2 + a_which);
			}
			SameLine();
			BeginDisabled(!c.pt.set || g_calRunning >= 0);
			if (Button("Calibrate")) {
				const auto& v = a_v;
				c.active = true;
				c.id = target.id;
				c.step = 0;
				c.phase = 0;
				c.requested = false;
				c.deaf = 0;
				std::copy_n(a_which == 0 ? v.screenSkin : v.screenHair, 3, c.undo);
				c.canUndo = true;
				c.msg = "Calibrating...";
				g_calRunning = a_which;
			}
			EndDisabled();
			if (g_calRunning == a_which) {
				SameLine();
				if (Button("Stop")) {
					g_calRunning = -1;
					c.active = false;
					c.msg = "Stopped.";
				}
			} else if (c.canUndo && c.id == target.id) {
				SameLine();
				if (Button("Undo")) {
					CalUndo(a_which);
					c.canUndo = false;
					c.msg = "Back to before the calibration.";
				}
			}
			SameLine();
			if (Button("Reset")) {
				std::fill_n(CalMult(a_v, a_which), 3, 1.0f);
				changed = true;
				c.msg.clear();
			}
			const float* m = CalMult(a_v, a_which);
			TextColored(kGrey, "Screen correction: x %.2f %.2f %.2f", m[0], m[1], m[2]);
			if (!c.msg.empty()) {
				TextWrapped("%s", c.msg.c_str());
			}
			PopID();
			return changed;
		}

		void Swatch(const char* a_id, const float a_rgb[3])
		{
			ColorButton(a_id, ImVec4(a_rgb[0], a_rgb[1], a_rgb[2], 1.0f), ImGuiColorEditFlags_NoTooltip, ImVec2(46.0f, 22.0f));
		}

		void NeckSeamTab()
		{
			const auto target = GetTarget();
			if (target.id == 0) {
				TextColored(kGrey, "Pick the player or an NPC in the Target tab first.");
				return;
			}
			auto v = GetValues(target.id);
			if (v.mode != kTextureMode) {
				TextColored(kWarn, "The neck seam tools need texture mode (PostPreset > Skin).");
				return;
			}
			const auto st = GetSettings();
			Text("Character: %s", target.name.c_str());
			if (auto assigned = AssignedPreset(target)) {
				TextColored(kWarn, "This character uses preset \"%s\": changes here are lost after loading unless you save them to it.", assigned->c_str());
				SameLine();
				if (SmallButton("Save to preset")) {
					Presets::Save(*assigned, GetValues(target.id), g_presetMessage);
					RefreshPresets();
				}
				if (!g_presetMessage.empty()) {
					TextColored(kGrey, "%s", g_presetMessage.c_str());
				}
			}
			bool changed = false;

			SeparatorText("Where");
			changed |= RadioButton("Whole head", &v.seamScope, 0);
			Tip("The colour change goes over the whole head. Always visible; the simplest way to match the head to the body.");
			SameLine();
			changed |= RadioButton("Only the neck zone", &v.seamScope, 1);
			Tip("Only near the seam, fading out. Use the blend settings below.");
			if (v.seamScope == 1) {
				changed |= Checkbox("Head side", &v.neckHead);
				SameLine();
				changed |= Checkbox("Body side", &v.neckBody);
				Tip("With both on, the head and the body each go half way.");
				changed |= Slider(st.expMeshSeam ? "Blend width" : "Blend height", "##neckheight", &v.neckHeight, 0.02f, 0.6f,
					st.expMeshSeam ? "How far from the real seam (from the meshes) the blend reaches, in texture size." :
									 "How far from the texture edge the blend reaches, as part of the texture's height.");
				TextColored(kGrey, st.expMeshSeam ? "Follows the real seam from the meshes." :
				                                    "Blends from the texture edge. For the real seam: Troubleshoot > Neck seam from the meshes.");
				if (st.expAutoNeck) {
					changed |= Checkbox("Texture auto neck (experimental)", &v.neckAuto);
					Tip("The older automatic match that measures in the textures (not on screen).");
				}
			}

			SeparatorText("Head against the body");
			changed |= Fine("Red", "##sr", &v.seamColor[0], 0.25f, 4.0f, "The head's red against the body. - / + = 0.5 %, << / >> = 5 %. Ctrl+click to type a value.");
			changed |= Fine("Green", "##sg", &v.seamColor[1], 0.25f, 4.0f, "The head's green against the body.");
			changed |= Fine("Blue", "##sb", &v.seamColor[2], 0.25f, 4.0f, "The head's blue against the body.");
			changed |= Fine("Brightness", "##stone", &v.neckTone, 0.25f, 4.0f, "The head lighter or darker against the body (0.25 = a quarter, 4 = four times).");
			changed |= Fine("Saturation", "##ssat", &v.seamSaturation, 0.0f, 2.5f, "The head more or less colourful against the body (0 = grey).");
			changed |= Fine("Strength", "##sstr", &v.seamStrength, 0.0f, 1.0f, "How much of the changes above is used: 0 = none, 1 = all.");
			if (std::fabs(v.neckWarmth) > 0.001f) {
				changed |= Fine("Warmth (old)", "##swarm", &v.neckWarmth, -1.0f, 1.0f, "From 0.3; set it to 0 and use red / blue instead.", 0.02f);
			}

			SeparatorText("Head light against the body");
			TextColored(kGrey, "On dark skin, gloss and subsurface show more than the texture colour: a light difference is a seam too.");
			changed |= Checkbox("Head gets the body's light", &v.headLightFromBody);
			Tip("The head gets exactly the same subsurface, rim light, gloss and shine values as the body "
				"(they start from different values in the game, so the same slider gives a different result).");
			if (!v.headLightFromBody) {
				changed |= Fine("Head subsurface", "##hwarm", &v.headWarmth, 0.0f, 3.0f, "The head's warm glow against the body's (Light on the skin > Subsurface).", 0.01f);
				changed |= Fine("Head rim light", "##hrim", &v.headRim, 0.05f, 3.0f, "The head's rim light against the body's.", 0.01f);
			}
			changed |= Fine("Head gloss", "##hgloss", &v.headGloss, 0.0f, 3.0f, "The head's shine against the body's.", 0.01f);

			SeparatorText("Advanced auto (what you see on screen)");
			TextColored(kGrey, "Hold still (Photo Mode helps). Pick a spot just above and just below the seam, close together, in the same light.");
			if (Button(g_points[0].set ? "Pick neck again" : "Pick neck")) {
				StartPick(0);
			}
			SameLine();
			if (Button(g_points[1].set ? "Pick body again" : "Pick body")) {
				StartPick(1);
			}
			SameLine();
			BeginDisabled(!g_points[0].set || !g_points[1].set || g_match.active);
			if (Button("Measure")) {
				StartAverage();
				g_matchMessage.clear();
			}
			SameLine();
			if (Button("Match")) {
				g_match = MatchRun{};
				g_match.active = true;
				g_match.id = target.id;
				std::copy_n(v.seamColor, 3, g_match.startColor);
				std::copy_n(v.seamColor, 3, g_undoColor);
				g_undoId = target.id;
				g_haveUndo = true;
				if (v.autoMatch && v.seamScope == 0) {
					g_matchMessage = "Matching... (the face match stays on; the head change comes on top of it)";
				} else {
					g_matchMessage = "Matching...";
				}
			}
			EndDisabled();
			if (g_haveUndo && g_undoId == target.id && !g_match.active) {
				SameLine();
				if (Button("Undo match")) {
					UndoMatch("undo button");
					g_haveUndo = false;
					g_matchMessage = "The head colour is back to what it was before the match.";
				}
			}
			if (g_match.active) {
				SameLine();
				if (Button("Stop")) {
					g_match.active = false;
					g_matchMessage = "Stopped.";
				}
			}
			if (g_avg.active) {
				TextColored(kGrey, "Measuring... (%d / %d)", g_avg.got, kSamples);
			}
			if (g_haveSeen[0] || g_haveSeen[1]) {
				if (g_haveSeen[0]) {
					Swatch("##seen0", g_seen[0]);
					SameLine();
					Text("neck %3.0f %3.0f %3.0f", g_seen[0][0] * 255, g_seen[0][1] * 255, g_seen[0][2] * 255);
				}
				if (g_haveSeen[1]) {
					Swatch("##seen1", g_seen[1]);
					SameLine();
					Text("body %3.0f %3.0f %3.0f", g_seen[1][0] * 255, g_seen[1][1] * 255, g_seen[1][2] * 255);
				}
				if (g_haveSeen[0] && g_haveSeen[1]) {
					const float d = Diff();
					TextColored(d < 0.015f ? kGreen : kWarn, "Difference: %.1f %%", d * 100.0f);
					if (g_spread > 0.04f) {
						SameLine();
						TextColored(kWarn, "  (the spots moved %.0f %% while measuring)", g_spread * 100.0f);
					}
				}
			}
			if (!g_matchMessage.empty()) {
				TextWrapped("%s", g_matchMessage.c_str());
			}
			if (const auto err = Probe::LastError(); !err.empty()) {
				TextColored(kWarn, "%s", err.c_str());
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
			SameLine();
			if (Button("Reset neck seam")) {
				std::fill_n(v.seamColor, 3, 1.0f);
				v.neckTone = 1.0f;
				v.neckWarmth = 0.0f;
				v.seamSaturation = 1.0f;
				v.seamStrength = 1.0f;
				v.headWarmth = 1.0f;
				v.headRim = 1.0f;
				v.headLightFromBody = false;
				SetValues(target.id, v);
				Apply(kAllParts);
			}
			SameLine();
			Checkbox("Live preview", &g_live);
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
				changed |= CalibrateRow(v, 0);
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
				if (Button("Same as the skin")) {
					// the skin's current colour, copied to the head
					v.headIndependent = true;
					v.headTone = v.tone;
					std::copy_n(v.color, 3, v.headColor);
					v.headContrast = v.contrast;
					v.headSaturation = v.saturation;
					v.headExact = v.exactColor;
					std::copy_n(v.target, 3, v.headTarget);
					v.headDetail = v.detail;
					v.headDetailSize = v.detailSize;
					v.headSet[0] = '\0';  // same skin set as the body
					v.faceTone = 1.0f;
					std::fill_n(v.faceColor, 3, 1.0f);
					changed = true;
				}
				Tip("Copies the skin's current colour settings (tone, colour, exact colour, contrast, saturation, smooth / sharp, "
					"skin set) to the head and switches Head independent on, so you can fine-tune only the head.");
				SameLine();
				if (Button("Original head")) {
					// the head as it is without this mod: no colour change, its own texture
					v.headIndependent = true;
					v.headTone = 1.0f;
					std::fill_n(v.headColor, 3, 1.0f);
					v.headContrast = 1.0f;
					v.headSaturation = 1.0f;
					v.headExact = false;
					v.headDetail = 0.0f;
					std::snprintf(v.headSet, sizeof(v.headSet), "-");
					v.headFile[0] = '\0';
					v.faceTone = 1.0f;
					std::fill_n(v.faceColor, 3, 1.0f);
					v.autoMatch = false;
					changed = true;
				}
				Tip("The head's own texture and colour, as without FMPostRacemenu (the body keeps its settings).");
				changed |= Checkbox("Head independent", &v.headIndependent);
				Tip("Off: the head follows the skin, with the colour offset below. On: the head gets its own colour settings.");
				if (v.mode == kTextureMode) {
					changed |= HeadFileRow(v);
				}
				if (v.headIndependent) {
					if (v.mode == kTextureMode && !v.headFile[0]) {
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
					TextColored(kGrey, "Neck seam: see the Neck seam tab.");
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
					changed |= CalibrateRow(v, 1);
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
			stChanged |= Checkbox("Exact colour on screen", &st.expScreenExact);
			Tip("Under Exact colour (skin and hair): pick a spot and calibrate, so the spot shows the picked colour on screen, "
				"after light and post-processing.");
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
			{
				auto io = GetIO();
				g_tick++;
				Probe::Tick(io->DisplaySize.x, io->DisplaySize.y);
				MatchTick();
				CalTick();
			}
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
				if (BeginTabItem("Neck seam")) {
					NeckSeamTab();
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
		g_pickWindow = SKSEMenuFramework::AddWindow(RenderPick, true);
		if (g_pickWindow) {
			g_pickWindow->IsOpen = false;
		}
		logger::info("Menu registered");
	}
}
