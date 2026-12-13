#pragma once

#include "SkinTone.h"

// One list of every setting with its name and allowed range. Presets and the co-save are stored
// name by name with it, so new settings never break old files or saves, and every value read
// back is checked.
namespace FMST::ValuesIO
{
	struct Field
	{
		const char* key;
		float* f{ nullptr };
		bool* b{ nullptr };
		int* i{ nullptr };
		float lo{ 0.0f };
		float hi{ 0.0f };
		char* s{ nullptr };  // text value (stored as "key=value" in the name, so older versions skip it)
		std::size_t sLen{ 0 };
	};

	std::vector<Field> Fields(Values& a_values);

	// "name=value" lines (preset files)
	std::string ToText(const Values& a_values);
	Values FromText(const std::string& a_text);  // missing or broken entries keep their default

	// co-save: a small name/value list per character
	void Write(SKSE::SerializationInterface* a_intfc, const Values& a_values);
	bool Read(SKSE::SerializationInterface* a_intfc, Values& a_values);
}
