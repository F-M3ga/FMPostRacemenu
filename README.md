# FMPostRacemenu 0.1

Skin **and hair** colours for the player and any NPC, after RaceMenu. Built on FM-SkinTone 0.8.1
(same features), plus hair and a clean hand-off with RaceMenu. Game files are never changed.

Requires SKSE, Address Library and SKSE Menu Framework. Menu: SKSE Menu Framework → FMPostRacemenu → Skin & Hair.

**Use FMPostRacemenu or FM-SkinTone, not both:** both recolour the same skin. The menu warns when both are loaded.

## Skin (as in FM-SkinTone 0.8.1)

- Texture mode (default, recommended) and shader mode (fast, experimental).
- Exact colour: the skin as the skin shader draws it gets exactly the colour you pick.
- Skin tone, colour, contrast, saturation, opacity, smooth / sharp, face matching, makeup recolour,
  subsurface, rim light, gloss, gloss colour, shine size, genitals (futa).
- Palette (`Palette.json`): FM-SkinTone's palette is copied in on the first start, otherwise it starts
  with 11 colours. Add colours in game (picker or hex), right-click to rename / move / remove.
- Presets, assignments, Keep, "My look in every save" (every character or only this one).
- Safe saving (temporary file + `.bak`), every setting checked when loading.

## Hair (new)

Everything with the game's hair shader: hair, brows, beards, wigs (also SMP hair).

- **Shader mode** changes the hair colour (tint). Light and instant.
- **Texture mode** recolours the hair texture, like the skin: tone, colour, contrast, saturation,
  opacity, smooth / sharp.
- **Exact hair colour**: texture mode measures the hair texture and makes the hair as the game draws
  it exactly your colour (before light). Shader mode gets close (it cannot measure the texture).
- Hair palette with 16 natural hair colours, and your own palette.
- Hair gloss, gloss colour, shine size.
- **Brows follow the hair** and **Beard follows the hair** (off: they keep their own colour).
  Found by the mesh, node or texture name ("brow", "beard", "mustache", ...).
- **Apply hair** changes only the hair. Presets, Keep and My look include the hair.

## 0.6.2

- One R G B row for skin, head and hair: with Exact colour on it is the colour it gets, with Exact colour off it is the
  filter over the texture (white = unchanged, plus Tone). The recommended colours and favourites work in both: they no
  longer switch Exact colour on; off, they set tone + filter that give that colour on an average skin texture.

## 0.6.1

- One "Colours" block (skin, head and hair): recommended colours first, your favourites right under them, "Add a colour"
  folded away. Right-click a recommended colour = "Add to favourites". In texture mode (and for hair) every swatch works
  the same way: it sets Exact colour to the colour the swatch shows.

## 0.6

- Experimental "Exact colour on screen" (Troubleshoot > Experimental). The exact colour is the colour *before* light;
  in game, sun, subsurface, gloss and Open Shaders / ENB change what you see. With this on, Skin and Hair get
  "Pick a skin spot / Pick a hair spot" and "Calibrate" under Exact colour: the mod reads that spot on screen (6
  readings averaged) and nudges a screen correction until the spot shows the picked colour (within 2 %, max 16 steps).
  It checks that the spot follows each change and undoes itself when it does not; "Undo" and "Reset" are there too.
  Hair needs texture mode and Exact colour (the hair is dyed).

## 0.5.1

- Fix: the face match ("Match face to body") undid every Neck seam change of the whole head, so the screen Match kept
  pushing the head colour up (to about 2x) without effect. The head change now comes after the face match.
- Screen Match: every measurement is the average of 6 readings a few frames apart (hair, breathing and idles move);
  it shows how much the spots moved; it checks that the neck spot follows each change, and stops and undoes the match
  when it does not (the spot is on the body or under hair); "Undo match" puts the values back.

## 0.5

- Neck seam: much bigger ranges (red / green / blue / brightness 0.25 – 4, saturation 0 – 2.5), << / >> = 5 % steps,
  - / + = 0.5 %, logarithmic sliders; the screen match can go that far too (16 steps, bigger steps).
- Head light against the body: "Head gets the body's light" copies the body's subsurface, rim light, gloss and shine
  onto the head; or set head subsurface / rim / gloss yourself. On dark skin with strong gloss and subsurface, a light
  difference is a big part of the seam.
- Overlays from other menus (Body Change NG / exmakeup moles, freckles, paint, tattoos) are no longer recoloured;
  ones changed by an older version get their own look back.
- Warning + "Save to preset" in the Neck seam tab when the character uses an assigned preset.

## 0.4

**Neck seam tab.** Its own tab next to PostPreset (texture mode):
- *Where*: the whole head (always visible) or only the neck zone (blend, head side / body side).
- *Head against the body*: red, green, blue, brightness, saturation and strength, with - / + buttons in 0.5 % steps.
- *Advanced auto (what you see on screen)*: **Pick neck** and **Pick body** hide the menu; click on the neck just above
  the seam and on the body just below it. The mod reads those spots of the final image (after the game's and Open
  Shaders' post-processing, before menus are drawn) and shows both colours and the difference. **Match** nudges the
  head step by step, reading the screen again after each step, until the difference is under 1 % (max 12 steps).
  Hold still while matching (Photo Mode helps) and pick two spots close together in the same light.

**Head.**
- **Same as the skin**: copies the skin's current colour settings and skin set to the head (Head independent on).
- **Original head**: the head's own texture and colour, as without this mod.
- **Head texture file**: pick the head's colour texture by path (relative to Data, or a full path such as
  `S:\...\femalehead.dds`). It wins over the head source and over Body Change NG's own head.

**Body Change NG.** Its generated heads (`textures\BodyChangeNG\Cache\skin-face\...\femalehead.dds`) now count as
normal heads, so a skin set can also replace the head. Skin set ids are now `root\folder` (they could show up as
`..\..\..\MO2portable\...` with MO2); pick the set again once.

## 0.3

**Skin source (skin sets).** In Skin you pick where the skin textures come from: as they are (game, BodyChange,
other mods) or a skin set folder. Every folder with `femalebody_1.dds`, `malebody_1.dds`, `femalehead.dds` or
`malehead.dds` under the skin folders is a set (default folders: `BodySkin`, `textures\BodyChange`,
`textures\FMPostRacemenu\Skins`, relative to Data; change them in Troubleshoot). With MO2 a mod's
`BodySkin\<set>\textures\actors\character\female\` folder shows up as a set. With *Head independent* the head can use
another set. A part the set has no file for stays as it is.

**Neck seam on both sides.** *Blend head* changes the neck end of the head, *Blend body* the top of the body skin;
with both on each side goes half way.

**Who wins (Troubleshoot).**
- RaceMenu (default off): off = RaceMenu takes the player over; on = our look comes back when RaceMenu closes.
- Texture-changing mods (default on): on = we recolour (or put the skin set back) when another mod swaps a skin
  texture; off = that part is left to the other mod.
- Custom follower skins (default off): off = characters with their own skin keep their textures (only recoloured);
  on = a skin set replaces them too.

**Experimental (Troubleshoot, all off by default).**
- Shader mode.
- Neck seam from the meshes: the blend follows the real head/body seam (read from the meshes in memory) instead of the
  texture edge.
- Auto neck match: measures the colour on both sides of that seam, as the skin shader draws it, and evens it out.
- Skin sets bring their maps: normal (`_msn`), specular (`_s`), subsurface (`_sk`) and face detail maps from the set.

## Menu (0.2)

Three tabs:

- **Target**: player, console selection, nearby list, and a short card of who is selected.
- **PostPreset**: preset dropdown with Load / Assign, all assignments as a dropdown, *My look every save*, then
  **Skin | Head | Hair**. Only the settings of the part you pick are shown.
- **Troubleshoot**: status, free texture slots, errors, settings (RaceMenu takes over, auto refresh), re-apply / reset.

## Head and neck seam (0.2)

- **Head independent**: off = the head follows the skin plus a head colour offset (tone + colour). On = the head
  has its own colour, exact colour, contrast, saturation and smooth / sharp.
- **Head gloss**: shine of the head against the body (a shine difference also reads as a line at the neck).
- **Neck tone / Neck warmth / Blend height** (texture mode): only the bottom of the head texture is changed, with a
  smooth fade upwards, so the head's neck edge can be matched to the body without changing the face.

## Hair fix (0.2)

Many hair textures are almost black (the strands live in the alpha channel), so multiplying them could never reach
a light colour. With **Exact colour** in texture mode the hair is now *dyed*: the texture gets the picked colour with
its own light/dark detail kept, and the hair tint is set to neutral so the game shows the dye as picked.

## Texture slots (0.2)

128 slots, and parts that use the same texture with the same settings now share one slot (a body has many parts
with the same few textures), so "All texture slots are in use" should not happen any more.

## RaceMenu

The mod never changes the player while RaceMenu (showracemenu, character creation) is open.

Settings → **RaceMenu takes over the player** (on by default):
- **On:** when RaceMenu opens, the player gets the original colours back and the player's settings
  here are reset to default, so RaceMenu shows and saves its own colours. The mod then leaves the
  player alone in that save (also Keep and My look) until you apply something to the player here
  again (or press a My look button). This is stored in the save.
- **Off:** the player is only left alone while RaceMenu is open; afterwards this mod's colours come back.

NPCs are not affected by RaceMenu.

## Files

- `SKSE\Plugins\FMPostRacemenu.dll`
- `textures\FMPostRacemenu\slot00.dds` ... (texture mode slots)
- `SKSE\Plugins\FMPostRacemenu\Settings.ini`, `Palette.json`, `Assignments.json`, `Presets\*.ini` -
  made when you save something (with MO2: in overwrite), each with a `.bak` backup
- Log: `Documents\My Games\Skyrim Special Edition\SKSE\FMPostRacemenu.log`
