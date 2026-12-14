-- FMPostRacemenu - skin and hair colours for the player and NPCs after RaceMenu (shader and texture mode)
includes("lib/commonlibsse-ng")

set_project("FMPostRacemenu")
set_version("0.6.0")
set_license("MIT")
set_languages("c++23")

add_rules("mode.debug", "mode.releasedbg")

-- DirectXTex: decode, recolour and upload the skin textures in texture mode
add_requires("directxtex", { configs = { dx12 = false } })
-- nlohmann_json: Assignments.json, Palette.json
add_requires("nlohmann_json")

target("FMPostRacemenu")
    add_rules("commonlibsse-ng.plugin", {
        name = "FMPostRacemenu",
        author = "F-M3ga",
        description = "Recolour skin and hair of the player or any NPC while you play, after RaceMenu. Game files are never changed."
    })

    add_packages("directxtex", "nlohmann_json")
    add_syslinks("d3d11", "dxgi", "ole32")
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN", "_SILENCE_ALL_CXX17_DEPRECATION_WARNINGS")
    add_files("*.cpp")
    add_headerfiles("*.h")
    add_includedirs(".")
    set_pcxxheader("pch.h")
