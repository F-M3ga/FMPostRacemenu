#include "ValuesIO.h"

#include <sstream>

namespace FMST::ValuesIO
{
	std::vector<Field> Fields(Values& v)
	{
		// keys never change: they are stored in presets and saves
		return {
			{ "mode", nullptr, nullptr, &v.mode, 0.0f, 1.0f },
			{ "tone", &v.tone, nullptr, nullptr, 0.0f, 3.0f },
			{ "colorR", &v.color[0], nullptr, nullptr, 0.0f, 2.0f },
			{ "colorG", &v.color[1], nullptr, nullptr, 0.0f, 2.0f },
			{ "colorB", &v.color[2], nullptr, nullptr, 0.0f, 2.0f },
			{ "contrast", &v.contrast, nullptr, nullptr, 0.2f, 4.0f },
			{ "saturation", &v.saturation, nullptr, nullptr, 0.0f, 3.0f },
			{ "faceTone", &v.faceTone, nullptr, nullptr, 0.0f, 2.0f },
			{ "faceColorR", &v.faceColor[0], nullptr, nullptr, 0.0f, 2.0f },
			{ "faceColorG", &v.faceColor[1], nullptr, nullptr, 0.0f, 2.0f },
			{ "faceColorB", &v.faceColor[2], nullptr, nullptr, 0.0f, 2.0f },
			{ "faceFollows", nullptr, &v.faceFollows },
			{ "autoMatch", nullptr, &v.autoMatch },
			{ "matchStrength", &v.matchStrength, nullptr, nullptr, 0.0f, 1.0f },
			{ "warmth", &v.warmth, nullptr, nullptr, 0.0f, 2.0f },
			{ "rim", &v.rim, nullptr, nullptr, 0.0f, 2.0f },
			{ "gloss", &v.gloss, nullptr, nullptr, 0.0f, 3.0f },
			{ "glossColorR", &v.glossColor[0], nullptr, nullptr, 0.0f, 2.0f },
			{ "glossColorG", &v.glossColor[1], nullptr, nullptr, 0.0f, 2.0f },
			{ "glossColorB", &v.glossColor[2], nullptr, nullptr, 0.0f, 2.0f },
			{ "body", nullptr, &v.body },
			{ "face", nullptr, &v.face },
			{ "keep", nullptr, &v.keep },
			{ "opacity", &v.opacity, nullptr, nullptr, 0.0f, 1.0f },
			{ "genitals", nullptr, &v.genitals },
			{ "shineSize", &v.shineSize, nullptr, nullptr, 0.1f, 4.0f },
			{ "recolorMakeup", nullptr, &v.recolorMakeup },
			{ "exactColor", nullptr, &v.exactColor },
			{ "targetR", &v.target[0], nullptr, nullptr, 0.0f, 1.0f },
			{ "targetG", &v.target[1], nullptr, nullptr, 0.0f, 1.0f },
			{ "targetB", &v.target[2], nullptr, nullptr, 0.0f, 1.0f },
			{ "detail", &v.detail, nullptr, nullptr, -1.0f, 1.0f },
			{ "detailSize", &v.detailSize, nullptr, nullptr, 0.25f, 4.0f },
			{ "glossFollows", nullptr, &v.glossFollows },
			{ "hair", nullptr, &v.hair },
			{ "hairTone", &v.hairTone, nullptr, nullptr, 0.0f, 3.0f },
			{ "hairColorR", &v.hairColor[0], nullptr, nullptr, 0.0f, 2.0f },
			{ "hairColorG", &v.hairColor[1], nullptr, nullptr, 0.0f, 2.0f },
			{ "hairColorB", &v.hairColor[2], nullptr, nullptr, 0.0f, 2.0f },
			{ "hairContrast", &v.hairContrast, nullptr, nullptr, 0.2f, 4.0f },
			{ "hairSaturation", &v.hairSaturation, nullptr, nullptr, 0.0f, 3.0f },
			{ "hairOpacity", &v.hairOpacity, nullptr, nullptr, 0.0f, 1.0f },
			{ "hairExact", nullptr, &v.hairExact },
			{ "hairTargetR", &v.hairTarget[0], nullptr, nullptr, 0.0f, 1.0f },
			{ "hairTargetG", &v.hairTarget[1], nullptr, nullptr, 0.0f, 1.0f },
			{ "hairTargetB", &v.hairTarget[2], nullptr, nullptr, 0.0f, 1.0f },
			{ "hairDetail", &v.hairDetail, nullptr, nullptr, -1.0f, 1.0f },
			{ "hairDetailSize", &v.hairDetailSize, nullptr, nullptr, 0.25f, 4.0f },
			{ "hairGloss", &v.hairGloss, nullptr, nullptr, 0.0f, 3.0f },
			{ "hairGlossColorR", &v.hairGlossColor[0], nullptr, nullptr, 0.0f, 2.0f },
			{ "hairGlossColorG", &v.hairGlossColor[1], nullptr, nullptr, 0.0f, 2.0f },
			{ "hairGlossColorB", &v.hairGlossColor[2], nullptr, nullptr, 0.0f, 2.0f },
			{ "hairShineSize", &v.hairShineSize, nullptr, nullptr, 0.1f, 4.0f },
			{ "browsFollow", nullptr, &v.browsFollow },
			{ "beardFollow", nullptr, &v.beardFollow },
			{ "headIndependent", nullptr, &v.headIndependent },
			{ "headTone", &v.headTone, nullptr, nullptr, 0.0f, 3.0f },
			{ "headColorR", &v.headColor[0], nullptr, nullptr, 0.0f, 2.0f },
			{ "headColorG", &v.headColor[1], nullptr, nullptr, 0.0f, 2.0f },
			{ "headColorB", &v.headColor[2], nullptr, nullptr, 0.0f, 2.0f },
			{ "headContrast", &v.headContrast, nullptr, nullptr, 0.2f, 4.0f },
			{ "headSaturation", &v.headSaturation, nullptr, nullptr, 0.0f, 3.0f },
			{ "headExact", nullptr, &v.headExact },
			{ "headTargetR", &v.headTarget[0], nullptr, nullptr, 0.0f, 1.0f },
			{ "headTargetG", &v.headTarget[1], nullptr, nullptr, 0.0f, 1.0f },
			{ "headTargetB", &v.headTarget[2], nullptr, nullptr, 0.0f, 1.0f },
			{ "headDetail", &v.headDetail, nullptr, nullptr, -1.0f, 1.0f },
			{ "headDetailSize", &v.headDetailSize, nullptr, nullptr, 0.25f, 4.0f },
			{ "headGloss", &v.headGloss, nullptr, nullptr, 0.0f, 3.0f },
			{ "neckTone", &v.neckTone, nullptr, nullptr, 0.25f, 4.0f },
			{ "neckWarmth", &v.neckWarmth, nullptr, nullptr, -1.0f, 1.0f },
			{ "neckHeight", &v.neckHeight, nullptr, nullptr, 0.02f, 0.6f },
			{ "neckHead", nullptr, &v.neckHead },
			{ "neckBody", nullptr, &v.neckBody },
			{ "neckAuto", nullptr, &v.neckAuto },
			{ "skinSet", nullptr, nullptr, nullptr, 0.0f, 0.0f, v.skinSet, sizeof(v.skinSet) },
			{ "headSet", nullptr, nullptr, nullptr, 0.0f, 0.0f, v.headSet, sizeof(v.headSet) },
			{ "seamScope", nullptr, nullptr, &v.seamScope, 0.0f, 1.0f },
			{ "seamColorR", &v.seamColor[0], nullptr, nullptr, 0.25f, 4.0f },
			{ "seamColorG", &v.seamColor[1], nullptr, nullptr, 0.25f, 4.0f },
			{ "seamColorB", &v.seamColor[2], nullptr, nullptr, 0.25f, 4.0f },
			{ "seamSaturation", &v.seamSaturation, nullptr, nullptr, 0.0f, 2.5f },
			{ "headWarmth", &v.headWarmth, nullptr, nullptr, 0.0f, 3.0f },
			{ "headRim", &v.headRim, nullptr, nullptr, 0.05f, 3.0f },
			{ "headLightFromBody", nullptr, &v.headLightFromBody },
			{ "screenSkinR", &v.screenSkin[0], nullptr, nullptr, 0.25f, 4.0f },
			{ "screenSkinG", &v.screenSkin[1], nullptr, nullptr, 0.25f, 4.0f },
			{ "screenSkinB", &v.screenSkin[2], nullptr, nullptr, 0.25f, 4.0f },
			{ "screenHairR", &v.screenHair[0], nullptr, nullptr, 0.25f, 4.0f },
			{ "screenHairG", &v.screenHair[1], nullptr, nullptr, 0.25f, 4.0f },
			{ "screenHairB", &v.screenHair[2], nullptr, nullptr, 0.25f, 4.0f },
			{ "seamStrength", &v.seamStrength, nullptr, nullptr, 0.0f, 1.0f },
			{ "headFile", nullptr, nullptr, nullptr, 0.0f, 0.0f, v.headFile, sizeof(v.headFile) },
		};
	}

	namespace
	{
		bool SetFloat(Field& a_f, float a_x)
		{
			if (!std::isfinite(a_x)) {
				return false;  // keeps the default
			}
			if (a_f.f) {
				*a_f.f = std::clamp(a_x, a_f.lo, a_f.hi);
			} else if (a_f.i) {
				*a_f.i = std::clamp(static_cast<int>(std::lround(a_x)), static_cast<int>(a_f.lo), static_cast<int>(a_f.hi));
			} else if (a_f.b) {
				*a_f.b = a_x != 0.0f;
			}
			return true;
		}

		void SetText(Field& a_f, std::string_view a_text)
		{
			std::string t(a_text);
			std::erase_if(t, [](char c) { return c == '\r' || c == '\n' || c == '\0'; });
			if (t.size() >= a_f.sLen) {
				t.resize(a_f.sLen - 1);
			}
			std::memset(a_f.s, 0, a_f.sLen);
			std::memcpy(a_f.s, t.data(), t.size());
		}

		float GetFloat(const Field& a_f)
		{
			if (a_f.f) {
				return *a_f.f;
			}
			if (a_f.i) {
				return static_cast<float>(*a_f.i);
			}
			return a_f.b && *a_f.b ? 1.0f : 0.0f;
		}
	}

	std::string ToText(const Values& a_values)
	{
		Values v = a_values;
		std::string out = "; FMPostRacemenu preset\n";
		for (auto& f : Fields(v)) {
			if (f.s) {
				out += std::format("{}={}\n", f.key, std::string(f.s, strnlen(f.s, f.sLen)));
			} else if (f.f) {
				out += std::format("{}={:.4f}\n", f.key, *f.f);
			} else if (f.b) {
				out += std::format("{}={}\n", f.key, *f.b ? 1 : 0);
			} else if (f.i) {
				out += std::format("{}={}\n", f.key, *f.i);
			}
		}
		return out;
	}

	Values FromText(const std::string& a_text)
	{
		Values v;
		auto fields = Fields(v);
		std::istringstream in(a_text);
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
			for (auto& f : fields) {
				if (key == f.key && f.s) {
					SetText(f, line.substr(eq + 1));
					break;
				}
				if (key == f.key) {
					try {
						SetFloat(f, std::stof(line.substr(eq + 1)));
					} catch (...) {
					}
					break;
				}
			}
		}
		return v;
	}

	void Write(SKSE::SerializationInterface* a_intfc, const Values& a_values)
	{
		Values v = a_values;
		auto fields = Fields(v);
		a_intfc->WriteRecordData(static_cast<std::uint16_t>(fields.size()));
		for (auto& f : fields) {
			// text values travel in the name ("skinSet=folder"); an older version sees an unknown name and skips it
			std::string key = f.key;
			if (f.s) {
				key += "=" + std::string(f.s, strnlen(f.s, f.sLen));
				if (key.size() > 255) {
					key.resize(255);
				}
			}
			const auto len = static_cast<std::uint8_t>(key.size());
			a_intfc->WriteRecordData(len);
			a_intfc->WriteRecordData(key.data(), len);
			a_intfc->WriteRecordData(GetFloat(f));
		}
	}

	bool Read(SKSE::SerializationInterface* a_intfc, Values& a_values)
	{
		Values v;
		auto fields = Fields(v);
		std::uint16_t count = 0;
		if (!a_intfc->ReadRecordData(count) || count > 512) {
			return false;
		}
		char key[256];
		for (std::uint16_t n = 0; n < count; ++n) {
			std::uint8_t len = 0;
			float x = 0.0f;
			if (!a_intfc->ReadRecordData(len) || a_intfc->ReadRecordData(key, len) != len || !a_intfc->ReadRecordData(x)) {
				return false;
			}
			const std::string_view k(key, len);
			for (auto& f : fields) {
				if (f.s) {
					const std::string_view key(f.key);
					if (k.size() > key.size() && k.starts_with(key) && k[key.size()] == '=') {
						SetText(f, k.substr(key.size() + 1));
						break;
					}
					continue;
				}
				if (k == f.key) {
					SetFloat(f, x);
					break;
				}
			}
			// an unknown name comes from a newer version: skipped
		}
		a_values = v;
		return true;
	}
}

namespace FMST
{
	void Sanitize(Values& a_values)
	{
		const Values def;
		Values d = def;
		auto now = ValuesIO::Fields(a_values);
		auto defaults = ValuesIO::Fields(d);
		for (std::size_t n = 0; n < now.size(); ++n) {
			auto& f = now[n];
			if (f.f) {
				*f.f = std::isfinite(*f.f) ? std::clamp(*f.f, f.lo, f.hi) : *defaults[n].f;
			} else if (f.i) {
				*f.i = std::clamp(*f.i, static_cast<int>(f.lo), static_cast<int>(f.hi));
			} else if (f.s && f.sLen > 0) {
				f.s[f.sLen - 1] = '\0';
			}
		}
	}
}
