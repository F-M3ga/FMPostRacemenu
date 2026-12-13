#pragma once

// Reads small spots of the final game image (after the game's and Open Shaders' / ENB post-processing,
// before menus are drawn on top): what the player really sees.
// Everything runs on the render thread, from a menu render callback.
namespace FMST::Probe
{
	// a spot to read, in menu (ImGui display) coordinates
	void Request(int a_index, float a_x, float a_y);
	// call once per frame from a render callback
	void Tick(float a_displayW, float a_displayH);
	// the spot's average colour (display values 0..1) once it was read; false while waiting
	bool Result(int a_index, float a_rgb[3], std::uint64_t* a_frame = nullptr);
	bool Pending();
	void Clear();
	std::string LastError();
}
