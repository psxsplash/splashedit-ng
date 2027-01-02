# Scene and asset files

A project is one folder. Paths inside project files are relative to the project root and use `/`.
Everything is plain text except images and audio, so scenes diff and merge in git.

## Project file (`*.psxsplashproj`)

One JSON file at the project's root, named after its folder, that opens the project and holds what
its scenes share. New projects have one.

```json
{
  "format": "splashedit-ng/project",
  "version": 1,
  "scenes": ["title.scene", "valley.scene"],
  "disc": { "volume": "MY_GAME", "licence": "psxsplash", "tracks": ["music/title.wav"] },
  "vram": { "prohibited": [{ "x": 512, "y": 0, "w": 64, "h": 64 }] },
  "player": { "exe": "mygame", "icon": "icon.png" },
  "fonts": [{ "name": "title", "source": "fonts/Inter-SemiBold.ttf", "size": 16 }]
}
```

`scenes` is the build list: the scenes Play and Export number from 0, in order, and the first is the
one the game starts in. `disc`, `vram` and `player` are the inspector's Disc, VRAM layout and
Standalone player sections. `fonts` are the fonts scenes share, written as in a scene's own `fonts`
(see UI below). All of these may be missing. Unknown keys beside them are kept. The string table,
`strings.json`, is a file of its own.

An older project has `scenes.list` (one path per line), `disc.json`, `vram.json` and `player.json`
in place of `scenes`, `disc`, `vram` and `player`. It keeps working as it is. To move it over, use
Make a project file at the bottom of the inspector's Project settings tab, or
`splashpack-cli project-file <folder>`: the four files go into the new one and are removed. Fonts
can only be shared in a project that has a project file.

A project file that is not valid JSON (a merge conflict, say), or that a newer SplashEdit made,
stops Play and Export with its name. The editor does not write to it until it reads again. When a
folder holds several, the first by name is used.

## Scene file (`*.scene`)

JSON, UTF-8, two-space indent, keys in the order given here. Unknown keys, and components of an
unknown type, are kept on load and written back after the known ones, so a file from a newer build
survives a save in an older one.

`version` changes only when an older build would read a file wrong. Files with no version, or a
version higher than the build's, fail to load. Additions an older build can skip keep the
version as it is.

```json
{
  "format": "splashedit-ng/scene",
  "version": 1,
  "settings": {
    "gteScaling": 100,
    "sceneType": "exterior",
    "fog": { "enabled": false, "color": [0.5, 0.5, 0.6], "density": 5 },
    "networkId": "",
    "script": null
  },
  "objects": [
    {
      "name": "Crate",
      "active": true,
      "transform": {
        "position": [0, 0, 0],
        "rotation": [0, 0, 0, 1],
        "scale": [1, 1, 1]
      },
      "components": [
        { "type": "mesh", "mesh": "assets/crate.mesh", "materials": [ { "texture": "assets/crate.png", "color": [1, 1, 1, 1] } ],
          "bitDepth": 8, "vertexColors": "baked", "flatColor": [128, 128, 128], "smoothNormals": true, "uvOffsetMaterial": 0 },
        { "type": "collider", "kind": "static" },
        { "type": "script", "lua": "scripts/crate.lua" }
      ],
      "children": []
    }
  ]
}
```

- `rotation` is a quaternion `[x, y, z, w]`; the editor shows Euler angles but stores this, so a
  save/load cycle is exact. Coordinates are Y-up, left-handed (the same space Unity uses), metres
  divided by `gteScaling` into GTE units at export.
- `objects` is a tree (`children`). **Canonical order** for everything the splashpack indexes by
  position (game objects, name table, mesh data, Lua files, texture packing ties) is depth-first
  pre-order over this tree in file order. The editor never reorders on save, so the order is the
  one the user sees in the hierarchy panel.
- `active: false` leaves the object, its lights and everything under it out of the pack: an object
  is exported only when it and every ancestor are active (Unity's `activeInHierarchy`), and the
  canonical order above skips the rest. `startActive: false` (written only when false) keeps the
  object in the pack but loads it hidden and without collision (object flag bit 0).
- `spawnPool: {"count": N, "name": "crates"}` (written only when set) makes the object a spawn pool:
  the pack holds N copies of it, back to back in the object table, all loaded inactive, which
  Lua's `Scene.Spawn("crates", x, y, z)` hands out and `Scene.Despawn` takes back (splashpack v35,
  spawn pool table). Without `name` the pool is called by the object's name. A prefab instance
  keeps its own `spawnPool`, like its active flags.
- Floats are written with the shortest representation that round-trips a 32-bit float.

Components so far (more are added feature by feature, matching the splashpack sections):

| type | fields |
|---|---|
| `mesh` | `mesh` (path to a `.mesh`), `materials` (one per submesh: `texture` path or null, `color` RGBA 0..1, and `bitDepth` 4/8/16 only on a material whose texture exports at its own depth instead of the component's, and `blend` `half`/`add`/`subtract`/`addQuarter` only on a semi-transparent one), `bitDepth` 4/8/16, `vertexColors` `baked`/`flat`/`mesh`/`painted`, `paintColors` (only once painted: the Scene view's painted layer, six hex digits `rrggbb` per vertex of the `.mesh` in its vertex order; `painted` exports it, or baked lighting when its length does not match the mesh), `flatColor` RGB 0..255, `smoothNormals`, `uvOffsetMaterial` (which texture a cutscene's UV offset track scrolls, counting the distinct textures (image and depth) in material order from 0; the inspector's UV offset row), `dynamicLighting` `auto`/`on`/`off`/`smooth` (whether runtime point lights light it on the console: `auto` when one reaches its bounds, otherwise each triangle in one shade; `smooth` lights every vertex with its own normal, or the averaged one with `smoothNormals`, at about three times the cost), `shadow` `blob`/`silhouette` (only when it casts one; core/shadow.hh), `shadowSize` (metres, a blob's radius) and `shadowDarkness` (percent), each only when not the default, `keep3dInFixedCameras` (written only when true: a static mesh stays drawn while a Fixed camera's background shows instead of being baked into it), `hidden` (written only when true: the object loads not drawn and without its shadow, but it still collides, triggers and runs its script; object flag bit 6, switched at run time by `Entity.SetVisible`), `facing` `upright`/`full` (written only when set: the mesh is drawn turned to the camera, about Y only or on every axis; its front is local +Z), `lods` (absent when none, at most 3: `mesh` (path to a `.mesh`, drawn in place of the object's own), `from` (metres from the camera to the nearest side of the object's bounds at which it starts; each larger than the one before), `untextured` (only when true: the average colour of each texture in its place)), `lodHideFrom` (only when above 0: metres from which nothing of the object is drawn) |
| `collider` | `kind`: `none`, `static`, `dynamic`; `platform` bool: on a static collider, the nav regions inside its box are flagged as a platform, the player jumps onto them and can walk off every edge |
| `script` | `lua`: path to a `.lua` file |
| `light` | `kind` `directional`/`point`/`spot`, `color` RGB 0..1, `intensity`, `range`, `spotAngle`, `innerSpotAngle`, `enabled` true, `runtime` false (point lights only: lit on the console and switchable from Lua instead of baked; up to 16 per scene and 4 per mesh, in scene order; a mesh lit at runtime leaves runtime lights out of its baked colours, any other mesh bakes them) |
| `player` | `playerHeight` 1.8 (eye height above the feet), `playerRadius` 0.5, `moveSpeed` 3, `sprintSpeed` 8 (units/s), `turnSpeed` 105.46875 (degrees/s at full stick), `sprintToggle` false, `stickThreshold` 0.5 (stick deflection, 0..1, at which stick directions press), nav bake fields (below), `jumpHeight` 2, `gravity` 20 |
| `navigation` | nav bake without a player: `agentHeight` 1.8, `agentRadius` 0.5, nav bake fields (below), `spawnAnchor` object name or null (null = this object) |
| `terrain` | `data`: path to a `.terrain` file with the height grid and the layer of each cell (`core/terrain.hh`), `sizeX`, `sizeZ` metres, `tileCells` 4 (the layer textures repeat every this many cells), `detailCells` 12 (written only when changed: full detail this many cells around the camera, 12 to 64), `asMesh` (written only when true: export its triangles instead of the grid, at most 64 cells a side). The object's `mesh` component has no `mesh` file; its `materials` are the layers |
| `trigger` | `shape` `"sphere"` or `"cylinder"`, absent for a box; `size` [1, 1, 1] before the object's transform (sphere: diameter x; cylinder: diameter x, height y, always upright), `lua` script path or null. The written box is the world AABB of the transformed box; the script gets `onTriggerEnter(index)` and `onTriggerExit(index)`. A scene with a script that uses `TriggerBoxes` gets a generated Lua file, loaded first, that maps each object's name to its index: `_G.TriggerBoxes = { Door = 0, ["Back yard"] = 1 }` |
| `hitbox` | `shape` as a trigger's; `center` [0, 0, 0] and `size` [1, 1, 1] before the object's transform; `groups` (of `"A"` to `"G"`) the object is in; `hits` (of those and `"player"`) the object's script gets `onCollision(self, other)` for. The object becomes a game object even without a mesh or script |
| `fixedCamera` | `h` 1..1024 (projection distance; 120 is 90 degrees tall), `layers` 0..8 (most depth slices per 16x16 tile when the export cuts the bake; 0 = the image only), `bitDepth` 16 or 8, `showAtStart`, `bakeQuality` `"full"` (lit per pixel by every light the export bakes, with soft shadow maps, rendered 4x each way and filtered down to 320x240; what a new camera gets) or `"ps1"` (drawn as the Scene view draws it, lit by the exported vertex colours; what a camera saved without the key loads as), `bake` (project path of the `.bgbake` file Bake wrote, or null). The camera looks along the object's +Z. A `.bgbake` is JSON `{format "splashedit-ng/background-bake", version 1, width 320, height 240, image (PNG), depth (raw little-endian uint16 per pixel, top row first: the GTE depth of what can cover a character, 0 for sky and upward-facing surfaces), tops (the same file for the upward-facing ones, which the export adds where nobody can stand; not in older bakes), hash (8 hex digits over what the bake was made of), h, occluders (pixels with a depth)}`, the files beside it |
| `walkoff` | `size` [1, 2, 0.5] box size before the object's transform (no offset). On active objects only: every nav boundary edge whose midpoint, at its region's floor height, lies inside the world AABB of the transformed box gets its `walkoffEdgeMask` bit, so the player can walk off it |
| `interactable` | `radius` 2, `shape` `"box"` to measure the radius from the sides of the mesh's bounds, absent for from the object's position, `button` 14 (pad bit, 14 = Cross), `repeatable` true, `cooldownFrames` 30, `showPrompt` false, `promptCanvas` "" (15 bytes kept), `lineOfSight` false, `facingAngle` 90 (degrees either side of forward, 0..180, only used with `lineOfSight`) |
| `agent` | `startEnabled` true, `moveSpeed` 2 (units/s), `stopDistance` 0.5, `vision` true, `visionRange` 8, `fov` 90 (the whole cone, degrees, (0, 360]), `visionRegionDepth` 2 (0..8 nav region hops), `hearingRange` 0 (0 = deaf), `alertTimeout` 90 (frames, 0..65535), `waypoints` [[x, y, z], ...] world positions (8 are exported), `stateClips` {state name: skin clip index} for the states `Idle`, `Patrol`, `Seek`, `Flee`, `Attack`, `Wander`, `Investigate`, `Custom` (absent = none; the index is into this object's `skin` clips). Active objects only; the object becomes a game object even without a mesh |
| `skin` | `clips` (paths to `.anim` files, 1..16), `fps` 1..30 [15], `clipSources` (model files whose animations were added onto this skeleton by joint name, written under `clips/<file>/` beside the model's meshes and imported again when either file changes; absent when none). Needs a `mesh` component whose `.mesh` has a `skin`. Lua plays a clip with `SkinnedAnim.Play(objectName, clipName)` |
| `audio` | `clip` WAV path or null, `clipName` "" (the name Lua plays it by), `sampleRate` 22050, `loop` false, `defaultVolume` 100 (0..128, how loud `playOnStart` is up close), `trimLeadingSilence` false, `playOnStart` false (the clip plays from the object when the scene starts, without a script; written only when true), `reverbSend` true (see Reverb), `nearDistance` 2 and `farDistance` 12 (metres, each written only when not the default, 0 <= near < far: `Audio.PlayAt` plays the clip at full volume up to the first and is silent from the second on; the export refuses a far of more than 15.99 times the GTE scaling). Channels are averaged to mono, resampled to `sampleRate` and encoded to SPU-ADPCM |

Nav bake fields, shared by `player` and `navigation` (defaults in brackets): `maxStepHeight` [0.35],
`walkableSlopeAngle` degrees [46], `navCellSize` [0.05], `navCellHeight` [0.025], `navMinRegionArea`
voxels [8], `navMergeRegionArea` voxels [20], `navMaxSimplifyError` [1.3], `navMaxEdgeLength` [12],
`navPartitionMethod` `watershed`/`monotone`/`layer` [`watershed`], `navDetailSampleDist` multiple of
the cell size [6], `navDetailMaxError` [0.025], `navMaxPlaneError` [0.15, editor warning only, does
not change the export].

The exporter uses the first active object (canonical order) carrying each of these. The player
start is the point straight below the player's position on the nearest upward-facing triangle of
any active mesh within 100 units, raised by `playerHeight` (no hit: the position raised by
`playerHeight`); its rotation is the player's world rotation. Without a player the start is the
`navigation` spawn point (or the origin) with no rotation, and height/radius come from `navigation`
(or 1.8/0.5). The nav mesh is baked from the meshes of objects with a `static` collider, with the
agent size of the player (or 1.8/0.5); if a `navigation` component exists, all its values win over
the player's.

### Rooms at start

A `room` component's `start` is what the game draws of the room when the scene loads: `portals`
(the default, not written: when the camera is in it or a portal leads there), `hidden` or `always`
(every frame, portals or not; it does not open the view into the rooms behind its own portals). `Room.SetVisible` and `roomVisible` tracks change it.

### Reverb

psxsplash's SPU reverb presets are saved by name: `off`, `room`, `studioSmall`, `studioMedium`,
`studioLarge`, `hall`, `halfEcho`, `spaceEcho`, `chaosEcho`, `delay` (`core/reverb.hh`, psx-spx
"SPU Reverb Examples"). Each key below is written only when it is not the default:
`settings.reverb` (the scene's preset, `off`) and `settings.cdReverb` (CD music feeds the reverb,
false); a `room` component's `reverb` (while the camera is in the room; none = the scene's); a
`trigger` component's `reverb` (while the player is in the box; none = not a reverb zone, the
smallest such zone wins); an `audio` component's `reverbSend` (the clip feeds the reverb, true).

### Field of view: `settings.projectionH`

The projection distance H psxsplash starts the scene with, 1 to 1024, written only when not 120 (the
engine's own, 90 degrees tall). The editor shows it in degrees; the export refuses a value outside
the range. `Camera.SetH`, a Fixed camera and a cutscene's Camera H change it while playing. A scene
left at 120 starts at what an earlier scene's `Camera.SetH` set, unless a scene in between had its
own value.

### Ambient: `settings.ambient`

`[r, g, b]`, 0..1, written only when not black (the default). The colour every Baked vertex starts
from before the scene's lights are added at export; the sum is clamped to 0.8 a channel as before.
Painted, Flat and Mesh vertex colours ignore it. psxsplash adds runtime lights to the baked colour,
so meshes lit at runtime get it too.

### Memory card saves: `settings.memCard`

Optional, after the other settings. What psxsplash's `MemCard.Save` names a save by and what the
BIOS memory card screen shows for it (Unity: the PSXData `MemCard*` fields). Each key is written
only when it differs from its default, and the object is left out when every key is at its default.

```json
"memCard": { "enabled": true, "region": "BE", "product": "SLES-01234", "title": "MY GAME",
             "icons": ["icons/save0.png", "icons/save1.png"] }
```

| key | default | meaning |
|---|---|---|
| `enabled` | false | pack the table; off, the header word is 0 |
| `region` | `"BA"` | exactly 2 ASCII letters: `BA` America, `BE` Europe, `BI` Japan |
| `product` | `"SLUS-00000"` | 1..10 ASCII characters, the game's product code |
| `title` | `"PSXSPLASH SAVE"` | printable ASCII, at most 32 characters, shown by the BIOS |
| `icons` | `[]` | 0..3 project-relative 16x16 images; 2 or 3 animate |

A save's filename is `region + product + key` (the key passed to `MemCard.Save`), cut at 20
characters, so with a 10-character product code only the first 8 characters of a key count. The
title can be overridden per save by `MemCard.Save`'s fourth argument. The console writes ASCII
titles only; `"`, `'`, `-`, `\` and `~` have no full-width form and show as `?`.

The icon frames are quantised together into one 16-colour palette (the record has one). Texels
with alpha below 0.5 are transparent and take palette entry 0; an icon with none of them uses all 16
entries for colours. No icon gives a blank one.

Export refuses (with a message saying what to change): a region that is not 2 ASCII characters, an
empty or longer than 10 character or non-ASCII product code, a title over 32 characters or with
non-ASCII characters, more than 3 icons, an icon that does not load or is not 16x16. It warns about
a region other than BA/BE/BI, an empty title, a title with one of the five `?` characters and no
icon. Nothing is checked while `enabled` is false.

Off, psxsplash keeps the configuration of the last scene it loaded that had one (built in:
BA, SLUS-00000, title PSXSPLASH, blank icon), so every scene of a game should carry the same
values: a save made under one product code is not found under another.

### UI: `fonts` and `canvases`

Two optional top-level arrays after `objects`.

```json
"fonts": [
  { "name": "title", "source": "fonts/Inter-SemiBold.ttf", "size": 16 },
  { "name": "pixel", "bitmap": "fonts/pixel.png", "glyphWidth": 8, "glyphHeight": 12 }
],
"canvases": [
  { "name": "hud", "visible": true, "sortOrder": 0, "defaultFont": null, "elements": [
    { "type": "box", "name": "bar", "visible": true, "rect": [0, -20, 0, 20],
      "anchorMin": [0, 1], "anchorMax": [1, 1], "color": [0.1, 0.3, 0.8] },
    { "type": "text", "name": "score", "visible": true, "rect": [8, 8, 120, 16],
      "anchorMin": [0, 0], "anchorMax": [0, 0], "color": [1, 1, 1], "text": "Score 0", "font": "title" }
  ] }
]
```

A text element's `"align"` (`"center"` or `"right"`, omitted when left) is where its text sits between
the left and right of its rect. psxsplash measures the text each time it draws it. A text wider than
the rect sticks out on both sides when centred and on the left when it is at the right.

A font is either `source`, a TTF/OTF rasterised at `size` pixels per em (4..64), or `bitmap`, a PNG
256 pixels wide of `glyphWidth` x `glyphHeight` cells from 0x20 in ASCII order (ink = alpha above
0.5). A bitmap font may give `advances`, 96 widths for 0x20..0x7F; without them each character
advances by its ink width plus `gap` (0..16, default 1; 0 makes characters touch), or by
`glyphWidth` when `monospace` is true (default false). Both are ignored when `advances` is given.
At most 3 fonts; names must be unique.

`"shared": true` marks one of the project's fonts, of that name. Loading the scene takes the font
from the project file (in the scene's folder, or up to four levels above it), so what the scene file
says about it is only a copy. Saving the scene writes a shared font that was edited back
to the project file, for every other scene that has it. Renamed, it is a new font of the project's
and other scenes keep the old one. When the project file no longer has the
font, the scene keeps its copy as a font of its own.

`"greyLevels": true` (either kind; omitted when false) keeps 15 levels of ink instead of one: a
bitmap's opaque pixel takes level `round(luma * 15)` (luma `0.299 r + 0.587 g + 0.114 b`, at least
1), a TTF texel `round(coverage * 15 / 255)` (0 is transparent) in place of the 96/255 threshold.
Level 15 is white, palette index 1, and level q below it index 16 - q, a grey of `round(q * 31 / 15)`
in each channel; the text colour still tints it. psxsplash before font palettes draws only the
white texels of such a font.

In the editor, the UI tab's canvas inspector (select a canvas, no element) has a Scene fonts
section that adds, edits and removes fonts: name, source file, size or glyph cells (and, for a
bitmap font without `advances`, Monospace and Gap), grey levels, with the sheet and VRAM each one
costs and a sample line. Renaming a font renames it in every text element that uses it; deleting one
puts those elements back on the system font. The link button shares a font with the project's other
scenes, and From project adds one they share; both show in a project with a project file. Each
change is one undo step.

A canvas's `defaultFont` (a font name, `null` for the system font; Unity's PSXCanvas.defaultFont)
is the font of its text elements whose own `font` is `null`. The export resolves it: such an
element is written with the default font's index, and a default font the scene does not have is an
export error. The canvas inspector's Default font row picks it; renaming or deleting the font
follows into it as into the elements.

Elements are drawn in array order. `type` is `box`, `text`, `progress`, `line`, `image` or
`triangle`. Colours are 0..1. Layout is in screen pixels: on each axis with `anchorMin` equal to `anchorMax`, `rect`
x (or y) is the offset of the top-left corner from that fraction of the screen and w (or h) the
size; with them apart the element stretches, x/y are the left/top insets and the right/bottom edge
is the `anchorMax` point plus x + w (or y + h). Per type: `text` has `text` (ASCII; at most 63 bytes
are kept) and `font` (a font name, `null` for the system font); `progress` has `background` and
`value` (0..100); `line` has `from` and `to` in screen pixels instead of `rect` and anchors;
`image` has `texture`, `bitDepth` (4, 8, 16) and `cutout` [true], and, only when it shows a cell of
a sprite sheet (a HUD sprite), `sheet` (a `spriteSheets` name) and `cell` (0..255, numbered as the
sheet's): the sheet's texture, bit depth and cutout then stand in for the image's own, and export
refuses a sheet the scene does not have or a cell past the sheet's last. With a sheet, `anim` names
one of its animations (absent when none): it plays while the image is shown, from the start, or with
`animAtStart` false [true] once a script calls `UI.PlayAnim`; `triangle` is described next.

A `triangle` fills three points of its rect:

```json
{ "type": "triangle", "name": "arrow", "visible": true, "rect": [100, 80, 64, 48],
  "anchorMin": [0, 0], "anchorMax": [0, 0], "color": [0.95, 0.6, 0.15],
  "points": [[0.5, 0], [1, 1], [0, 1]], "vertexColors": [[1, 1, 1], [0.5, 0.5, 0.5], [0.5, 0.5, 0.5]],
  "texture": "textures/arrow.png", "bitDepth": 4, "cutout": true, "uv": [[0, 0], [1, 0], [0, 1]] }
```

- `points` [`[[0.5, 0], [1, 1], [0, 1]]`] are x, y fractions 0..1 of the rect, so moving, anchoring and
  resizing the element (also from Lua or a UI Position track) move and scale the triangle. Each lands on
  the nearest pixel; as with every PS1 polygon the pixels on its right and bottom edges are not drawn.
- `vertexColors`, one colour per point, multiply `color`: 0.5 (byte 128) leaves it as it is, 1 doubles
  it. Omitted when all are neutral. Colours that differ are shaded across the triangle.
- `texture`, `bitDepth`, `cutout`, `sheet` and `cell` are those of an `image`; without a texture or sheet
  the triangle is untextured. `UI.SetFrame` does not step a triangle's cell. With a texture, `color`
  tints it as an image's does: 0.5 shows it as it is.
- `uv` is the texture point under each point, as fractions 0..1 of the texture (of the cell, with a
  sheet). Omitted when equal to `points`: the texture then lies over the rect, at 1:1 one texel per
  pixel, and the points cut their triangle out of it. Mapping is affine. A 1 is the texture's far edge:
  whatever the element's size, no pixel shows a texel past it.

A triangle partly off the screen is cut by the screen's edges, where the other types are squeezed into
what is left. One wider than 1023 or taller than 511 pixels, or with a point outside -1024..1023, is not
drawn at all.

### Sprite sheets: `spriteSheets`

```json
"spriteSheets": [
  { "name": "hero", "texture": "textures/hero.png", "bitDepth": 4, "cellWidth": 16, "cellHeight": 16,
    "anims": [{ "name": "walk", "firstFrame": 0, "frameCount": 4, "frameDuration": 8, "loop": true }] }
]
```

A sheet is a texture cut into `cellWidth` x `cellHeight` cells [16 x 16], numbered row by row from 0
at the top left; `bitDepth` is 4 [default], 8 or 16, and the texture is packed with cutout on (texels
under half alpha are transparent). Each animation plays `frameCount` [1] cells from `firstFrame` [0],
each for `frameDuration` [6] vsyncs (psxsplash counts 60 a second from real time), and `loop` [true]
starts it again after the last cell, else it stops there. Missing keys read as the defaults in
brackets (an animation's `name` is `idle`); a scene without sheets has no `spriteSheets` key.

The splashpack carries the sheets and animations only (psxsplash's sprite table, v22); sprites are
made from Lua with `Sprite.Create("sheet")` and played with `Sprite.PlayAnim(id, "anim")`.
`Sprite.AnimIndex` searches every sheet for the first animation of that name, so animation names
must be unique across the scene. Export refuses more than 16 sheets or 64 animations, an empty or
repeated sheet name, an empty animation name, a missing texture, a texture that is not a whole number
of cells, a cell side outside 1..255, more than 255 cells, an animation outside its sheet's cells,
fewer than 1 frame, a frame time outside 1..255 and a sheet whose grid would leave its 256 x 256
texture page once packed. Names are stored cut to 24 characters (a warning says so).

In the editor, the scene inspector (nothing selected) has a Sprite sheets section: Add sheet picks a
project image and names the sheet after it; the selected sheet's name, texture, bit depth and cell
size, and its animations (name, first cell, frames, frame time, loop) are edited there, each change
one undo step, with a preview playing the selected animation from the converted texture at
psxsplash's timing.

### Cutscenes: `cutscenes`

An optional top-level array, played from Lua with `Cutscene.Play(name)`.

```json
"cutscenes": [
  { "name": "intro", "durationFrames": 120,
    "tracks": [
      { "type": "objectPosition", "target": "Crate",
        "keyframes": [ { "frame": 0, "value": [-1.5, 0, 4], "interp": "linear" },
                       { "frame": 120, "value": [1.5, 0, 4], "interp": "easeOut" } ] },
      { "type": "uiProgress", "target": "hud/bar", "keyframes": [ { "frame": 0, "value": [0, 0, 0] } ] }
    ],
    "audioEvents": [ { "frame": 30, "clip": "door", "volume": 100, "pan": 64 } ],
    "skinEvents": [ { "frame": 0, "object": "Arm", "clip": "wave", "loop": true } ] }
]
```

Camera and object position and rotation tracks can have `"axes": "y"`, the axes they drive (some of
`xyz`, absent for all three; the others keep what they have), and `"relative": true`, keys that are
offsets from where the target is when playback starts. For `objectRotation` both work from the
rotation the object has in the scene.

The console applies `tracks` in their order in the file: where a follow path and a position track
drive the same target, the later one wins.

Track types and the units of `value`: `cameraPosition`, `objectPosition` (scene units; at most 8 PSX
units, 8 x gteScaling, from the origin), `cameraRotation`, `objectRotation` (Euler degrees, as the
object transform), `objectActive`, `uiCanvasVisible`, `uiElementVisible`, `rumbleSmall` (x above 0.5
= on), `uiProgress` (0..100), `uiPosition` (x, y in pixels, the element's `rect` offset), `uiColor`
(0..1), `cameraH` (projection distance, 1..1024), `rumbleLarge` (0..255), `objectUVOffset` (texels,
0..255), `lightPosition`, `lightRadius` (scene units, at most 8 PSX units), `lightColor` (0..1),
`lightIntensity` (as the light's `intensity`, at most 8), `lightEnabled` (x above 0.5 = on),
`particle` (a one-shot command per key, fired once when playback reaches its frame: x is the action,
0 stop, 1 play, 2 burst, 3 clear; y the particle count for a burst; `interp` is ignored and the
export writes step), `roomVisible` (one-shot, as `Room.SetVisible(room, visible, force)`: x the
room index, the Room objects in scene order from 0, y visible and z force, above 0.5 = on),
`luaEvent` (one-shot, calls the scene script's `onTimelineEvent(id, arg)`: x the id of one of the
scene's `timelineEvents`, y the arg, both -32768..32767). For the one-shot types `interp` is ignored
and the export writes step. Object tracks target an object with a mesh by name, `uiCanvasVisible` a
canvas name, other UI tracks `canvas/element`, light tracks an object whose light has `runtime` on,
`particle` tracks an active object with a particle emitter; camera, rumble, `roomVisible` and
`luaEvent` tracks have no target (one room track can drive several rooms, key by key). Particle, room
and Lua event tracks play in cutscenes and animations. A room key past the scene's rooms, a Lua event
id the scene does not name and an id or arg outside int16 fail the export. `interp` is `linear`, `step`,
`easeIn`, `easeOut` or `easeInOut`. Frames run at 30 per second; keys are at frames 0..8191 and
may be in any order. Audio events name an audio component's `clipName`; `volume` is 0..128 [100],
`pan` 0..127 [64]. Skin events start a clip on an object with a skin component, as
`SkinnedAnim.Play` would: `object` is the object name, `clip` one of its clip names, `loop` [false].

At most 16 cutscenes, 16 tracks each, 64 keys per track, 64 audio events and 16 skin events. Names
are 1..24 characters. A target or clip that does not exist fails the export.

### Animations: `animations`

An optional top-level array, played from Lua with `Animation.Play(name)`. Up to 8 run at once.
An animation is a cutscene without `audioEvents` and without camera tracks (`cameraPosition`,
`cameraRotation`, `cameraH`), which fail the export; the limits are the same except tracks: at most 8 per animation.

```json
"animations": [
  { "name": "lift", "durationFrames": 60,
    "tracks": [ { "type": "objectPosition", "target": "Crate",
                  "keyframes": [ { "frame": 0, "value": [0, 0, 4] }, { "frame": 60, "value": [0, 1.5, 4] } ] } ],
    "skinEvents": [ { "frame": 0, "object": "Arm", "clip": "raise" } ] }
]
```

### Timeline events: `timelineEvents`

An optional top-level array after `animations`: the names `luaEvent` keys fire, each with an
explicit id (renaming or removing one leaves the other keys alone). A key stores the id.

```json
"timelineEvents": [ { "name": "Door", "id": 3 }, { "name": "Alarm", "id": 1 } ]
```

`name` is a Lua identifier (letters, digits and `_`, not starting with a digit, not a keyword) and
unique; `id` is unique and -32768..32767; anything else fails the export. The Timeline's event
dropdown adds a new name with the largest id plus one. The export gives scripts the names as
constants: a generated Lua file (`<timeline>/events.lua`, never on disk, `core/timelineevents.cpp`)
loaded before every other script, after the strings library, sets
`_G.TimelineEvents = { Door = 3, Alarm = 1 }`, so the scene script can write
`if id == TimelineEvents.Door then`. A scene with no events gets no such file.

## Mesh file (`*.mesh`)

JSON, the imported form of a model: what the exporter consumes after any importer (glTF, OBJ, FBX)
has run. Arrays are flat.

```json
{
  "format": "splashedit-ng/mesh",
  "version": 1,
  "positions": [x0, y0, z0, x1, ...],
  "normals": [ ... ],
  "uv": [u0, v0, ...],
  "colors": [r0, g0, b0, a0, ...],
  "submeshes": [ [i0, i1, i2, ...], ... ]
}
```

`normals`, `uv` and `colors` may be absent; when present they have one entry per position. Each array's
length must be a multiple of its tuple size. Bounds are computed from `positions`.

A skinned mesh adds `skin`:

```json
"skin": {
  "joints": [ { "name": "hip", "parent": -1, "position": [0, 1, 0], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] }, ... ],
  "inverseBind": [ 12 floats per joint, 3x4 row-major ],
  "vertexJoints": [ 4 joint indices per vertex ],
  "vertexWeights": [ 4 weights per vertex ]
}
```

Joint transforms are local to the parent (`-1` = mesh space) and give the rest pose; a parent comes
before its children. `inverseBind` maps mesh space to each joint's space at bind time and may be
left out, in which case the inverse of the rest pose is used. The PS1 skins rigidly: each vertex
follows the joint with its largest weight. psxsplash draws at most 64 joints.

## Animation clip (`*.anim`)

```json
{
  "format": "splashedit-ng/anim",
  "version": 1,
  "name": "walk",
  "length": 1.0,
  "loop": true,
  "channels": [
    { "joint": "knee_l", "property": "rotation", "interpolation": "linear",
      "times": [0, 0.5, 1.0], "values": [x, y, z, w, ...] }
  ]
}
```

`property` is `position`, `scale` (3 values per key) or `rotation` (quaternion, 4 values);
`interpolation` is `linear` (rotations slerp) or `step`. Joints without a channel hold their rest
pose. `name` is what Lua plays and is 1..24 characters; names are unique per object.

`loop` [false] says what happens when the clip ends: a looping clip starts over, one that plays once
holds its last frame until something plays another clip. An Agent state's clip takes its loop from
here too, so a one-shot clip on Idle, Patrol, Seek, Flee or Wander freezes the agent's pose (the
editor warns). Model import sets it from the clip's name: it loops when a word of the name (split at
non-letters and at a lower-to-upper case change, any case) starts with `idle`, `walk`, `run`, `jog`,
`loop`, `cycle`, `patrol`, `swim`, `fly`, `breath` or `hover`, so `Walk`, `IdleLong`,
`Armature|Running` and `walk_cycle` loop and `Attack`, `Death` and `Prune` play once (a name like
`Rune` loops too). The Skinned animation section of the inspector shows and flips it per clip,
rewriting the file as an undoable edit.

Export samples each clip at the skin's `fps`. A looping clip stores `round(length * fps)` frames over
`[0, length)`: the engine wraps from the last frame to the first and blends between them, so the end
pose is not stored a second time (2.4.0 stored it, which held the loop seam for one frame). A one-shot
clip stores the frames at `i / fps` up to and including the end pose.

## Images

PNG, 8-bit RGBA. A channel value `c` is read as `c / 255` in 32-bit float. Sizes above 256 are
downscaled at import (the PS1 texture page limit). Texels with alpha below 0.5 are see-through where the
image is drawn with cutout.

Two files beside an image hold what the project sets on it, both with `"version": 1`:

- `<image>.texture.json`: `transparent` is a `"#rrggbb"` colour, for images without an alpha channel.
  Texels of exactly that 8-bit colour are read with alpha 0, at every bit depth and wherever the image
  is used (meshes, sprite sheets, UI images, bitmap fonts, decals). Without the key or the file no colour
  is see-through. A file that does not parse fails the export. The inspector's Transparent colour row
  writes it, and the Project panel moves it with the image.
- `<image>.palette.json`: the palette of a 4 or 8 bpp mesh texture outside a palette group (`source`,
  `file`, `entries`, `cycles`; `core/texture.hh`).
