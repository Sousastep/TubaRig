# TubaRig Biomes

Biomes are switchable visual styles for TubaRig's **Rig**, **Bindings**, and **Visuals** patch
canvases (including Split view). They change how boxes, ports, and signal cords read without
touching audio DSP, patch files, or compilation.

The sidebars, toolbar, Perform view and the Takes, Presets and MIDI windows take the biome's colours
too, kept flat and plain: panels in the colour of its boxes, text in its ink, borders in its quieter
outline (`biome::panelPalette`). PD and High Contrast keep the theme's own.

---

## Musician Guide

### Switching and previewing biomes

You can switch biomes from any of three places:

- **Toolbar:** click the left or right side of the **Biome** button (`<` and `>`) for the previous or
  next biome, or its middle for the menu (on narrow windows, the button moves to the toolbar overflow
  menu).
- **Keyboard:** press `Cmd+B` to open the **Biome** menu.
- **Biome Gallery:** choose **Biome Gallery…** from the **Biome** menu to open an owned preview
  window showing all fifteen biomes side-by-side (3 columns × 5 rows on wide windows; scroll for the lower rows) with miniature patches.
  - Responsive grid: 3 columns on wide windows, 2 columns on medium windows, 1 column on narrow
    windows.
  - Pointer or keyboard: arrow keys, `Home`, and `End` move across cards; click or press
    `Return`/`Space` to apply immediately (the window stays open so you can compare).
  - Press `Escape` or click **Close** to hide the gallery and return keyboard focus to the main
    canvas.

**Return to PD at any time.** Choose **PD** in the **Biome** menu or click the **PD** card (or the
**Return to PD** button) in the Biome Gallery to revert immediately. The active biome is stored on
its own in `biome.json`—it never modifies your patches, `appearance.txt`, or `accessibility.json`.

### Independent of Theme and Accessibility

Biomes compose orthogonally with:

- **Theme:** `Light`, `Dark`, and `High Contrast`
- **Accessibility settings:** `Follow System Contrast`, `Differentiate Without Color`, and
  `Reduce Motion`

In **High Contrast**, every non-PD biome collapses decorative fills, grids, and textures back into
the high-contrast paper and face colors, keeps primary box labels opaque white (≥ 7:1 AAA contrast),
and uses crisp geometry and strokes to distinguish roles and crossings.

### The fifteen biomes

| Biome | Key | What it does |
| --- | --- | --- |
| **PD** | `pd` | Classic flat straight-line patching. Zero extra canvas overhead. |
| **Drafting** | `drafting` | Architectural/schematic look with crisp ground, chamfered corners and port tabs, and local crossing arcs/breaks for dense patches. |
| **Underpass** | `underpass` | Raised bevelled faceplates, subtle directional contact/cast shadows, machined socket collars, and right-angle cables (`StreetRouter`): each keeps a lane of its own, hops over the ones it crosses on a small bridge, and splits at a dot. They go round boxes, or fade under them; traced paths are lifted. |
| **Cut Paper** | `cut-paper` | Collaged cardstock with distinct silhouettes per block role (`processor`, `source`, `target`, `modulator`, `io`), notched slot ports, diamond mod punches, and layered elevation. |
| **Night Garden** | `night-garden` | Botanical herbarium: daylight ink-on-vellum in Light mode, restrained nocturnal accents in Dark mode, asymmetric specimen labels, bud/seed sockets, and smoothstep tapered stems. |
| **Loom** | `loom` | Routed woven ribbons that bundle cords leaving shared outlets into parallel multi-strand tracks with mitred doubled rails, local crossing breaks, and perpendicular latency ticks. |
| **Mecha HUD** | `mecha-hud` | Cockpit telemetry frames (`30 u` tall, `DIN Condensed Bold`) with floating sight brackets, vernier ticks, clipped jack saddles, and `LoomRouter` harness routing. |
| **Cyberdeck** | `cyberdeck` | Heavy asymmetric armor cartridges (`28 u` tall, `Menlo Bold`) with unequal chamfers, stepped left spine, transverse status slots, recessed jacks, and armored traces on `LoomRouter` paths. |
| **Callout** | `callout` | Sculpted sci-fi annotation cards (`32 u` tall, `Futura Medium`) with raised double-stepped header tabs, target-lock socket rings, and precision leaders on `LoomRouter` paths. |
| **Black Tide** | `black-tide` | Smoked optical glass slides (`30 u` tall, `Optima Bold`) floating over midnight water, with a cyan rim, a violet crescent, round bezels with a hollow iris, and tapering cables that sway like medusa filaments, with fine strands beside the long audio ones. |
| **Jellybean** | `jellybean` | Glossy raspberry-gel and peach milk-glass lentils (`34 u` tall, `Avenir Next Demi Bold`) with a curved gloss on the left dome, bonded socket ears, candy centres, and gravity-sagging candy ropes (striped close up). |
| **Ion Kiln** | `ion-kiln` | Chamfered borosilicate bus bars (`32 u` tall, `DIN Alternate Bold`) with an amber furnace glow along the bottom, square-bore collars, and rounded industrial neon pipes. |
| **Mossgrove** | `mossgrove` | Split chestnut logs under cushion moss (`34 u` tall, `Georgia Bold`) in a warm, uneven canopy of light. Cables are vines with leaves that slowly open and close; those of one outlet climb down a bark trunk together, tied with withies, and leave it as boughs. |
| **Sporeglow** | `sporeglow` | Toadstools lit from within (`34 u` tall, `Trebuchet MS Bold`) over pools of glowing mycelium. Cables are hyphae with light travelling along them; those of one outlet run close together in a glowing sheath, with a bright node where each forks off. Only sockets make connections. |
| **Clearwater** | `clearwater` | Translucent bodies (`34 u` tall, `Avenir Next Demi Bold`) in sunlit turquoise shallows over a moving net of caustics. Cables are currents; those of one outlet share a river bed with foam banks and part in a delta of long bends. A covered one shows through the water. |

In **Loom**, **Mecha HUD**, **Cyberdeck**, **Callout** and the three living biomes, clicking near a shared socket opens a keyboard- and pointer-friendly
**strand chooser** menu so you can pick an individual cord inside a bundled ribbon.

The three **glass** biomes float about a centimetre above the floor: every box casts a soft shadow
on the cables beneath it, and a cable passing under a box shows through the glass as a dim
continuation (in High Contrast it is hidden, and faces are flat and opaque). The text band of every
glass face keeps a nearly opaque coat (84 % Light, 94 % Dark), so labels stay at least 7:1 whatever
passes underneath. Their cables are true curves, drawn without corners at any zoom (Black Tide's filaments, Jellybean's sagging ropes, Ion
Kiln's rounded pipes); the routes you click, insert onto and drag are exactly the ones drawn. In High
Contrast a flash in a glass biome is a solid square outline instead of a fading glow.

### The living biomes

**Mossgrove**, **Sporeglow** and **Clearwater** move slowly: leaves, glints, rising motes and
shifting light, all about 30 times a second. Routes and boxes never move, so clicking and dragging
behave as in any other biome. The motion pauses (the resting picture is drawn) under **Reduce
Motion**, in **High Contrast**, in Gallery previews and in `--snapshot` captures, and the clock stops
while a canvas is hidden.

Detail emerges with the zoom in four tiers: below 0.75 plain shapes and cables; from 0.75 the
first growth and motes; from 1.35 finer texture and travelling glints; from 2.2 veins, gills and
microbubbles. Endpoints, labels, states and cable styles never fade. In **High Contrast** they are
flat and opaque, and a flash is a solid square outline.

#### Ecology: ornaments that live and let go

Each living box grows its own ornaments across its **full width** (not a fixed row at one end):
narrow boxes (`40-45 u`) get one or two, medium (`120 u`) two to four, wide (`220-240 u`) four to
seven, left, middle and right. Every box id gets its own individual layout, always clear of ports,
of each other and (Mossgrove) of the bottom root curls. Layouts are generated from the box id, size
and port counts only, so they never change between runs.

- **Clearwater** condenses calmly: microbeads gather and coalesce into a hanging bead that swells
  for most of its cycle (about 80 %). Only rarely, for about 5 % of the cycle, does a bead neck and
  drip; the drop falls (never farther than the clear space beneath it), splashes in two expanding
  rings that fade out before the cycle wraps. At `t = 0` every lower droplet is calm.
- **Sporeglow** toadstools pin and grow, mature, then senesce and lean; the cap detaches, tumbles
  down into the background while fading, and releases a small puff of spores. The stalk shrinks back.
- **Mossgrove** leaves bud and unfurl, mature, then warm to autumn and loosen. The largest blade lets
  go and flutters side to side while drifting down toward the bottom of the visible canvas, fading
  as it goes. From zoom `1.35`, cable vines also carry leaves that scale up with the open
  clearance around them (space-aware: crowded cables stay bare).

Three small animals roam the open floor of the three worlds, each exploring on its own and
sometimes visiting what the ornaments shed: the **Woodland Squirrel** (Mossgrove), the
**Bioluminescent Luna Moth** (Sporeglow) and the **Sunlit Koi Fish** (Clearwater). They keep clear
of box interiors and route around them, and are hidden in **High Contrast**. At `t = 0.0` (the resting
picture, **Reduce Motion**, snapshots) each stands in an unoccluded open spot, deterministically.

Six more animals keep the other biomes company. They are quiet explorers: each strolls the open
floor, now and then stops at a cable crossing or a box corner to look at it, and rests still when
the picture is frozen.

| Biome | Animal | What it does |
| --- | --- | --- |
| **Black Tide** | Bioluminescent Moon Jellyfish | Drifts and pulses its bell, trailing glowing tentacles. |
| **Jellybean** | Confectionery Guinea Pig | Trundles along, sniffs and hops in small bursts. |
| **Ion Kiln** | Molten-Glass Inchworm | Reaches, arches and pulls itself forward, glowing at the joints. |
| **Mecha HUD** | Tactical Scout Robot | Sweeps its sensor and scans a landmark in short steps. |
| **Cyberdeck** | Neon Cyber-Ladybug | Scuttles, opens its wing cases and blinks its status light. |
| **Callout** | Companion Survey Drone | Hovers, banks and scans a landmark with a thin beam. |

These six biomes now join Mossgrove, Sporeglow and Clearwater on the throttled ~30 Hz animation
clock, with the same accessibility rules: the animals are hidden in **High Contrast**, and frozen
at `t = 0.0` (the deterministic resting picture, in an open spot clear of cables) under **Reduce
Motion**, in Gallery previews, in `--snapshot` captures and while the canvas is hidden. On the
Visuals canvas their motion is gently attenuated (half strength).

#### Interactive critters

All nine animals react to you. Their rest, roam and interaction poses are deterministic functions
of the patch, the view and the clock, so a replayed picture matches.

- **Click to feed.** Click an empty spot of the background and a treat lands there, one bespoke
  treat per biome: an acorn (Mossgrove), a nectar spore-drop (Sporeglow), a koi pellet
  (Clearwater), a plankton cluster (Black Tide), a baby carrot (Jellybean), a molten ember bead
  (Ion Kiln), a micro energy cell (Mecha HUD), a data-chip wafer (Cyberdeck) and a calibration
  prism (Callout). The animal sprints to it (`sprintToFood`), stops a short stand-off away
  and eats (`eatFood`) with its own bite animation and crumbs, then chains to the next treat or
  goes back to roaming. Any empty spot will do: it finds a way round the boxes, squeezes past them
  in a narrow gap, and goes behind them only when there is no other way. Up to **four** treats queue; a fifth replaces
  the oldest. Treats survive the clock wrapping at the hour.
- **Treks.** Most minutes an animal walks to a far spot and stays there for the next one, so it gets
  round the whole visible canvas; at `4×`, where the view follows it, round the whole patch.
- **Object inspection.** Now and then, instead of a plain stroll, an animal walks up to a box and
  looks it over (`inspectBox`), keeping a per-animal stand-off from the edge it picked and facing
  the edge's outward normal.
- **Cable investigation.** It may also follow a cable's tangent and examine it from one side
  (`inspectCable`), with small marks travelling along the cable. Both inspections hold for about
  2.4 s and each animal has its own style.
- **Switching biomes keeps the animal where it is.** The new biome's animal appears at the spot the
  old one stood (nudged out of any box), with no fade, and carries on calmly from there. Treats
  you dropped but nobody ate yet carry over too. At `t = 0.0` (Reduce Motion, snapshots) the animal
  rests at the handed-over point.
- **Editing round an animal.** Dragging boxes, rewiring and scrolling don't interrupt its minute: it
  carries on until a moved box is in its way, then makes way (it glides, never jumps) and starts a
  calm minute from there. An inspection or encounter whose box or cable has moved is dropped.
- **The koi turns.** Its body eases toward its path at a fish's pace and lies still while it hangs
  in place; at an inspection it noses up to a box or lies along a cable. This carries over from
  frame to frame; after a gap in time it is simply in place.
- **Following a critter at maximum zoom.** At `4×`, the canvas follows an animal that nears the
  edge of the view with a critically damped auto-scroll (no overshoot). Any manual scroll, pan or
  drag, or zooming out, stops it at once.
- **Two polish refinements:** the Ion Kiln inchworm is plumper, and the Callout survey drone has a
  small asymmetric telemetry antenna, so it no longer reads as a UI reticle.

The three HUD/FUI biomes use thicker borders, custom fonts, and taller boxes (`28–32 u` vs. the
classic `20 u`). Switching biomes never rewrites your saved model coordinates—if a dense patch
becomes snug under a taller HUD biome, you can space boxes out without affecting any other biome.

### Non-persisting CLI preview flags

Launch flags override preferences for the current process only without saving to disk:

```text
TubaRig --biome pd|drafting|underpass|cut-paper|night-garden|loom|mecha-hud|cyberdeck|callout|black-tide|jellybean|ion-kiln|mossgrove|sporeglow|clearwater
        --theme light|dark|hc
        --split
        --zoom <factor>
        --biome-gallery
        --size <WIDTHxHEIGHT>
        --snapshot <file.png>
        --no-audio
```

`--size WIDTHxHEIGHT` applies to `--biome-gallery` or `--snapshot`. `--snapshot` automatically
skips CoreAudio, captures a 2× PNG, and quits.

---

## Developer Guide: Adding a 16th Biome

The engine (`engine/`), shared layer (`shared/`), CLI tools (`tubarig-render`, `tubarig-player`,
`tubarig-mcp`), and `tubarig-tests` must stay free of `yup_gui` and `yup_gui_markup`.

### 1. Register metadata and palettes (`app/ui/BiomeData.h`)

This header depends only on `yup_core` so headless unit tests can verify it directly.

- Add a value to `tubarig::biome::Id`.
- Add a `Descriptor { Id, key, name, available }` entry to `registry`.
- Add Light and Dark `PaletteHex` entries in `paletteFor (Id, theme::Mode)`.
  High Contrast automatically returns the shared `theme::Mode::highContrast` palette; keep all
  primary box labels in `ink` / `detail` so HC text stays AAA-legible.
- Add a caption string to `tubarig::gallery::caption (biome::Id)` in `app/ui/BiomeGalleryLayout.h`.

### 2. Author YUI drawings and register resources

Create `app/ui/yui/<name>.yui` for the biome's reusable YUI surfaces/drawings.

1. Instantiate **every** new drawing inside `app/ui/yui/biome_sheet.yui` (YUP's `yup_yui_tool verify`
   skips uninstantiated drawings). The three living drawings are instantiated in
   `biome_sheet_living.yui` instead: a second sheet because one holding every biome would be taller
   than Metal's 16,384 px texture limit.
2. Add `app/ui/yui/<name>.yui` to `tubarig_yui_files` in `CMakeLists.txt`.
3. Add `app/ui/yui/<name>.yui` to the `yup_yui_tool lint` list in `justfile`'s `yui-verify` target.

### 3. Reuse `YuiStampCache` and provide a native fallback

`app/canvas/YuiStampCache.{h,cpp}` renders YUI faces once per quantized zoom bucket (`2^(k/4)`,
32 MB / 512 LRU entries, invalidated on `biome::appearanceRevision()`). Gallery miniatures render
inside `YuiStampCache::PrivateScope` so they never evict live canvas stamps.

Every non-PD biome **must** provide a native `yup::Graphics` fallback when YUI stamps fail to load
or compile (`TUBARIG_YUI_BREAK=compile|missing|broken`), and stay fast at 60 fps during steady state
and continuous zoom sweeps.

### 4. Implement `CanvasBiome` and wire factory

- Subclass `CanvasBiome` in `app/canvas/<Name>Biome.{h,cpp}`, reusing shared helpers from
  `app/canvas/BiomePaint.h` (`CordPass` caches fan/pitch tables on `CordGeometry::rebuildCount()`).
- If the biome needs non-straight cord paths (like Loom, Mecha HUD, Cyberdeck or Callout), implement a
  `CordRouteProvider` and return it from `routeProvider()`. For ordered bundles, `LoomRouter` takes a
  `Style` (lane pitch, bend sizes, smooth or straight): the living biomes' are in `bundles::`, and
  `LivingBiome::buildTrunk` draws what holds a bundle together.
  `StreetRouter` (Underpass) gives right-angle routes: the cables of one outlet form a tree, those of
  different outlets keep a lane apart (`pitch`), and a corner without a tangent is a junction. The
  bridges are only drawn (`UnderpassBiome::layStreets`): clicks follow the flat street. The idea
  comes from [Hydridae](https://github.com/decaprox/hydridae-neo) (MIT, Nikolay Golikov); no code was copied.
- If the biome uses thicker borders, taller/wider boxes, outer stamp bleed, or custom typography
  (like Mecha HUD, Cyberdeck, and Callout), override `boxMetrics()` (`BoxMetrics`) and
  `boxTypography()` (`BoxTypography`) on `CanvasBiome`. `Canvas` resolves system fonts with theme
  fallbacks, caches per-box measured layouts and `variantBounds()` hit regions, and preserves the
  legacy `20 u` / `0.6 em` JetBrains Mono path when `boxTypography()` is `std::nullopt`.
  If the biome uses taller boxes or bleed, add its miniature spacing/bleed entry in
  `app/ui/BiomeGalleryWindow.cpp`.
- A floating biome overrides `paintBoxShadows()` (one call per ordinary frame, after all cords and
  before the first face): batch every box's footprint into one feathered fill per layer, culled to
  the viewport, so shadows cost no stamp bytes. The glass biomes share `app/canvas/GlassBiome.{h,cpp}`
  (a `GlassLook` of constants plus a few shape hooks): `CurveRouter` routes, dim continuations under
  glass, crossing glints, sliding latency ticks, and bodies stamped in three parts (18 u ends and a
  stretched 8 u middle, raster bucket capped at sqrt 2 up to zoom 1.8), so a whole zoom sweep needs
  three stamps per bucket, LOD and Visuals whatever the box widths. Rim, states, sockets and text are
  native. `biome::isGlass()` switches Canvas to solid (alpha-free) flashes in High Contrast.
- Register the new class in `createCanvasBiome()` inside `app/canvas/CanvasBiome.cpp`.
- Leave PD's `nullptr` fast path in `app/canvas/Canvas.{h,cpp}` untouched.

### 5. Verify before landing

- Update `tests/AccessibilityTests.cpp` (enabled registry checks, palette readability, and High
  Contrast AAA checks).
- Run the gates:
  - `just build` (twice if Xcode's first pass misses a newly added `.cpp` file)
  - `just yui-verify`
  - `just test` (full suite)
  - `just rtsan`
  - `just canvas-fps 5 --no-audio`
- Capture the 19-shot matrix and run benchmarks:
  - `./scripts/capture-biome-matrix.sh <key>`
  - `./scripts/biome-bench.sh`
- Test native fallback with `TUBARIG_YUI_BREAK=compile` (and `missing`/`broken` if applicable).
- Log any newly discovered YUP bugs or gaps in `YUP_UPSTREAM.md` without editing `third_party/yup/`.
