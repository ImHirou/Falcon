# Rendering and the Graphics API setting

Video Settings has a **Graphics API** button: *Prefer OpenGL* or *Prefer Vulkan* (the game's own labels; there is no "Default"). The
choice is kept in `falcon_options.txt` as `graphicsBackend:opengl` / `graphicsBackend:vulkan` (an old `graphicsApi:<number>` is still
read: 0 and 1 mean OpenGL, 2 Vulkan). It takes effect the next time the game starts. `--graphics-api opengl|vulkan` chooses for one run.

The window is made for the API that was chosen (`Window`, src/platform/window.cpp): Vulkan needs a window without an OpenGL context. When Vulkan
cannot be used (no loader, no device of version 1.3, anything failing while it starts) the window is made for OpenGL instead, and the start-up log says why:

```
[falcon] graphics API: opengl - vulkan cannot be used (no Vulkan loader on this PC (vulkan-1.dll / libvulkan.so.1)): drawing with opengl
[falcon] graphics API: vulkan
[falcon] Vulkan 1.3.260 on AMD Radeon RX 580 2048SP
```

## How the Vulkan renderer works (src/vulkan/)

**The renderers are not changed.** They draw through the functions of `falcon/gfx/gl.hpp`, which are pointers (`gl::DrawArrays`, `gl::BufferData`, ...). With OpenGL the pointers
point into the driver. With Vulkan they point into `src/vulkan/gl_*.cpp`: an implementation, on Vulkan, of the part of OpenGL 3.3 (and the one 4.3 call, multi-draw-indirect) that
the game uses. The measured size of that part: about 85 functions, no geometry shaders, no compute, no instancing but one attribute divisor, no multisampling, 6 programs (9 with the
blur and the cube). That is small enough to be written out completely and exactly, which is why the plan below (an interface, and every renderer ported to it) was not taken first:
it would have meant rewriting working, tuned OpenGL code, with no way to tell the two apart afterwards; this way every frame the OpenGL path draws is also a test of the Vulkan one,
and the OpenGL path is untouched.

| file | what it holds |
|---|---|
| `vk_api.*` | the Vulkan entry points, loaded by hand through GLFW (nothing is linked against a Vulkan library; a PC without one still starts the game) |
| `vk_core.*` | instance, device selection, memory, the two frames in flight (command pool, fence, host-visible arena, descriptor pools, timer queries, deferred destruction) |
| `vk_swapchain.*` | the backbuffer (the window's picture and its depth), the swapchain, the copy onto it at the end of a frame |
| `vk_backend.cpp` | `start`, `stop`, `present`: what `Window` calls |
| `gl_buffers.cpp` | buffers (`STREAM_DRAW` in the frame's host memory, the rest on the device, written through staging) and vertex arrays |
| `gl_textures.cpp` | textures (2D, 2D array with mip levels, 3D, cube; RGBA8, R8, RGBA16F), samplers, framebuffers, mip generation |
| `gl_programs.cpp` | programs, uniforms (read out of the SPIR-V: a name becomes an offset in one uniform block), the pipeline cache |
| `gl_draw.cpp` | passes (dynamic rendering), clears, the draws, the fixed-function state |
| `gl_misc.cpp` | read-back, timer queries, fences, `GetString`, putting it all into `gl::` |
| `spirv_reflect.*`, `shader_registry.*`, `spirv_data.*` | reading names out of SPIR-V; which Vulkan shader is the twin of a GLSL one; the compiled SPIR-V |

Conventions that make the two draw the same picture:

- **Targets are stored the way OpenGL stores them**: the first row is the bottom. Every target (the window's picture, the blur's textures) is drawn with an ordinary viewport, so a texture
  that was drawn into is sampled exactly as in OpenGL, scissor rectangles need no flip, and `glReadPixels` is a copy. Only the copy onto the swapchain turns the picture over. The
  price: counter-clockwise (OpenGL's front face) is clockwise to Vulkan, which the pipelines are made with.
- **Depth**: OpenGL's clip depth runs -w..w, Vulkan's 0..w. Every vertex shader ends with `gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5`, which gives the depth OpenGL gives.
- **Frames**: the first call of a frame begins its command buffer; swapping the buffers submits it. A pass is opened by the first draw to a target and closed when the target changes, a copy
  must be made, or the frame ends (copies cannot happen inside a pass). Layouts are tracked per image. Two frames are in flight; objects that are replaced or deleted are destroyed when
  the frame that may still use them is done. `glFenceSync` is the number of a submission.
- **Window with no swapchain**: captures and `--background` never show a frame, so they only draw into the backbuffer and read it back.

### Shaders

The game's shaders are GLSL 330 text given to `gl::ShaderSource`. Each has a **twin** for Vulkan in `src/vulkan/shaders/` (GLSL 450: explicit locations, one uniform block with the
names the 330 shader gives its uniforms, samplers at set 1), compiled to SPIR-V by `tools/compile_vk_shaders.mjs` (`glslangValidator`, from the Vulkan SDK or the package
`glslang-tools`) into `src/vulkan/spirv_data.cpp`, which is committed: building the game needs no shader compiler. A GLSL shader names its twin with a comment line, `// vk: gui.frag`;
the `#define LIGHT_LUT` and `#define FLAT_NORMAL` lines of the world shader choose the variants of its twin (specialization constants).
**When a shader changes, its twin has to change too**; the CI draws the same frames with both APIs and shows how far apart they are.

When a shader changes: `cmake -S . -B <scratch dir> -G Ninja -DFALCON_COMPILE_SHADERS=ON` and `cmake --build <scratch dir> --target falcon_vk_shaders`. That fetches glslang 16.6.0 (its
libraries only, built from source: no SPIRV-Tools, no Python; `tools/compile_spirv.cpp` is the small command-line front end) and rewrites `src/vulkan/spirv_data.cpp`. Use a scratch
build directory outside the repository (the build takes a few minutes the first time). Without glslang, `glslangValidator` from the Vulkan SDK works too: `node tools/compile_vk_shaders.mjs <path to it>`.

### Checking it

`falcon_vulkan_tests` reads the SPIR-V back (no graphics card) and checks that each program has the uniforms, samplers and vertex inputs of its GLSL 330 original.

Pictures: the same frame with `--graphics-api opengl` and `--graphics-api vulkan` (hidden window, `--capture`), then `falcon_image_diff a.png b.png <max-rms> <diff.png>`. Measured on an
RX 580 (Vulkan 1.3.260), 1280x720, 2026-11-15: title screen, a world (sea, cliff, held arm, hotbar), the pause menu, the inventory, third person (F5) and the Options screen over the
blurred panorama all agree with OpenGL to an RMS of 0.04..0.5 (of 255), except where something moves between two runs: the animated water and the panorama's rotation differ by
as much between two OpenGL runs as between OpenGL and Vulkan. `--bench` runs on Vulkan too; GPU time of the world pass and CPU time per frame are the same as OpenGL's within the
spread between runs (3.6..4.7 ms GPU at render distance 12), the process's working set is far smaller (about 165 MB against 1.1 GB peak; the cause was not investigated, probably the OpenGL driver's system-memory copies of the buffers).
Not measured: other GPUs and drivers, anything with the validation layer (it is not installed on that PC), resizing, fullscreen, and a visible window.

`FALCON_VK_VALIDATION=1` turns the validation layer on where it is installed (messages go to stderr, tagged `[vulkan] validation`); `FALCON_VK_DEVICE=<part of a name>` chooses among
several devices. The `Vulkan` workflow (`.github/workflows/vulkan.yml`) is meant to draw the title screen and a world on Mesa's software Vulkan (lavapipe) with the layer on; it has not
run yet.

### What it needs, what is not done

Vulkan 1.3 (dynamic rendering, synchronization2), the vertex formats the meshes use (16-bit integers read as numbers), and a queue that draws and shows frames. Not done: pipelines are
made when first needed (a short stall the first time a state is seen; there is no pipeline cache on disk), the driver's memory is allocated in blocks of one object each (a few hundred
objects), there is no transfer queue, and it is only measured on one GPU (see above).

## Levels of detail (LODs): src/render/lod_renderer.*, src/worldgen/lod_surface.*

Beyond the chunks that are loaded, the world is drawn as columns, the way Distant Horizons and Voxy draw it (both draw their distant blocks with the real block textures, lit with the game's
light map, which is what makes them look like the world and not like a map): every cell is a block-shaped column with a flat top, with a wall where the next cell is lower, and every
face carries the picture of its block. Only the surface is ever made: no caves, no underground, no chunk (see below). Video Settings > LODs: a checkbox (on or off), **LOD Distance** (a slider, 64 to 8192 chunks, every doubling the same width) and **LOD View Strength** (Low,
Medium or Full Detail). The three are saved as lodsEnabled, lodChunkRadius and lodDetail, and the presets set them (Fast: off; Fancy: 128 chunks, Medium; Fabulous!: 256, Full).

* **Where the heights come from: no chunk is generated for a LOD.** The **near circle** (a little past the loaded chunks) reads the exact height of every column (*Direct*,
  OverworldGenerator::surfaceHeightNear: the real search on every 4th column, the others from the interpolation corrected by the column just made): 15-16 microseconds a column at
  1-block cells, mean error 0.8 blocks, 98% within 4. The **middle** is *Residual*: the preliminary surface plus the real height difference on every 4th column, interpolated (6-7 microseconds a column, mean error 1.7-2.8 blocks, 89-92%
  within 4, land drowned 0.0-0.6%). The **far end** is *Approximate*: the preliminary surface on a 4-column grid, interpolated (1.2-1.7 microseconds a column, mean error 8-11
  blocks): a shape for the horizon, not the ground. The colour's biome lookup is cached per coarse place (one cell near, two in the middle, four far) because a biome is 2.5
  microseconds and many columns share one. The old *Chunk* mode (whole chunks, 16 microseconds a column, mean error 0.4) stays in `falcon_bench_chunks` to compare, but the renderer
  no longer uses it. The colour is the biome's (grass tint from its climate, sand, snow where it is cold at that height, rock above the trees, the water's own colour and depth), with a few
  percent of lightness varying from cell to cell. Trees generate in natural clusters forming rounded 5x5 crowns that merge into continuous forest canopies (rather than noisy isolated 1-block spikes).
* **No cracks.** Quads of different sizes meet along T-junctions, and the rounding of their edges left pinholes through which the sky showed. Every vertex says which corner of its quad it is (Vertex::face, from bit 3) and the vertex shader grows the quad by a sub-pixel margin (`min(0.04, 0.005 + 0.00002 * dist)`) in its own plane without distorting mountain silhouettes.
* **Ambient occlusion & cliff shading.** The vertex shader darkens the base of cliff walls (corners 0 and 3) by an ambient occlusion factor (0.82), producing smooth vertical shading and depth in mountain valleys like Distant Horizons.
* **Atmospheric exponential fog.** Fog uses an exponential-squared curve (`1.0 - exp(-fogNorm^2 * 3.5)`) beginning right past the loaded chunk border, giving distant terrain realistic atmospheric haze without a harsh linear fog wall. Water features subtle horizon fresnel reflections and vibrant biome water coloring.
* **Zoom: a spyglass makes the chunks it looks at.** What is far is a LOD, and a spyglass (field of view x 0.1) shows it ten times as big, where the LOD's flat columns and the
  haze are all there is to see. While the spyglass is up (GameSession::update, singleplayer only) WorldRenderer::setZoom is told where the camera looks and how wide the view is,
  and the chunks beyond the render distance whose middle lies in that cone (the view's half-angle plus 5 degrees, plus a chunk's own width) out to 10 x the render distance (at most
  60 chunks) are generated, lit, meshed and drawn as real chunks, exactly like the near ones (the LODs under them are drawn over by the chunks). A ring of two chunks round the cone
  is generated too, so that the light and the faces at the edge have their neighbours, but only the cone itself is drawn (WorldRenderer::drawable). The fog, the far plane and the
  reach of the section search follow the cone (WorldRenderer::drawRadius), the LODs' haze starts where the cone ends, and entities in the cone's chunks count as rendered
  (isChunkRendered). When the spyglass goes down the chunks go to the cache like any chunk out of range. Test aids: FALCON_TEST_ZOOM=1 holds a spyglass to a pinned camera
  (--cam), FALCON_NO_ZOOM_CHUNKS=1 leaves the cone out (to compare), FALCON_TEST_CONE="16,25" draws a cone of real chunks 16 degrees either side, turned 25 degrees from where the
  camera looks, with the normal view (real chunks beside LODs).
* **Where the chunks end and the LODs begin.** With LODs on, the chunks are a circle of chunks round the player's chunk (dx^2 + dz^2 <= render distance^2, WorldRenderer::drawable; the ring of chunks beyond it
  that exists for the light and the meshes is not drawn), and the LOD shader cuts that same circle out of the LODs cell by cell (LodRenderer::render's hole: the corner of the player's chunk, relative to
  the camera, and the radius), whatever the tiles that hold the cells look like. The sea is the exception: it is not cut but drawn as a dark backdrop (the sea floor's colour) under the chunks, because the chunks'
  water is see-through and at the edge of the circle the eye looks through it past the last chunk, where nothing else is behind it (a pale band). Quads of the sea carry bit 5 of Vertex::face (kFlatPictureBit):
  the shader reads their picture at its smallest size, so the sea is one colour near and far. The far plane of the chunks counts the height of the eyes (WorldRenderer::farPlaneFor): a camera at y 430 looks at
  chunks 360 blocks below it. The cut is only as wide as the chunks that are really there (WorldRenderer::chunkCircleReady: the nearest chunk of the circle that has not all its meshes in ends it, so
  a chunk the player has just flown up to shows the LOD, not a hole), and it ends a pixel and a half inside the edge of the circle (the LOD's cut and the chunks' edge are rasterized separately; a pixel
  that neither had was a dotted line that flickered as the camera moved). A coarser tile that stands in for a leaf whose tile is not there yet is not drawn together with the finer tiles under it (they
  fought over every pixel): the area changes from the coarse tile to the fine ones when all of them are there.
* **Textures, sharper.** The picture is sampled one mip level sharper than the hardware would choose (a bias of -1): a block of the far terrain is a pixel or three wide, and the plain
  choice melts every picture into its average colour, which looks like flat colour. This keeps the grain of grass, stone and leaves (with a little shimmer). Leaf cutout holes are preserved without darkening water.
* **The five types.** A cell is 1, 2, 4, 8 or 16 blocks wide (a block, two blocks, four blocks, half a chunk, a whole chunk), the finest next to the loaded chunks (Distant Horizons'
  own list). Past the fifth the cells keep doubling (32, 64, ...) only so that a radius of thousands of chunks can be reached; they look like the fifth. Low Detail starts at 8 blocks
  (types 4 and 5), Medium and Full at 1. Coarse stand-in tiles remain at true world elevation (`bias = 0.05f`) so distant sea level and mountains never drop into trenches.
* **What a face looks like.** Every quad is drawn with the picture (a layer of the chunks' own block texture array, BlockModels::layerFor) of the block it shows, laid on once a block
  (the shader makes the coordinates from the position in blocks and the array repeats, so a 16-block cell shows 16 x 16 tiles) and mip-mapped, so far away a block is its average colour;
  tinted by the biome (grass, leaves, water: the game's own colour maps), shaded by the way it looks (up 1, north and south 0.8, east and west 0.6) and multiplied by the sky light of the
  world's light map (so LODs follow the time of day and the brightness option like the chunks). Leaf holes are the dark inside of the tree. Vertex: x, y, z, picture, tint, face (12 bytes).
* **What a cliff shows.** The wall of a column is cut into bands by what the ground is made of (LodColumn::ground, from the biome and the height), each its own block's picture: the
  topmost block (a grass block's side), three blocks of earth (dirt; sand over sandstone; terracotta; snow over rock or over earth), then stone and, under y 4, deepslate; bare rock is stone
  all the way. A forest column stands on its ground: its leaves are the first band (LodColumn::canopy, ::tree). A wall costs a quad a band (at most kMaxBands = 6), about a third more
  video memory than flat walls (95 MB for 900 tiles at Medium, 256 chunks).
* **Which cells where.** Tiles are 32 x 32 cells. A quadtree splits a tile while its cell would be more than k times its distance wide: Low Detail k = 1/40 (cells from 8 blocks), Medium
  k = 1/100 (from 2), Full k = 1/200 (from 1: the cells next to the chunks are blocks). So the cells double in width each time the distance doubles, and a radius of 8192 chunks is
  nine levels of detail and a few hundred tiles (23 MB at Low).
* **Making them, nearest first.** The world's worker pool makes the tiles in three circles: the near one (exact heights), the middle (*Residual*) and the far end (*Approximate*).
  Every wanted tile first gets a coarse stand-in three levels up (*Approximate* too) so the horizon is covered at once; then the tile itself. The queue orders the near stand-in, the
  near tile, the middle stand-in, the middle tile, the far stand-in, the far tile; a finished tile is meshed there (a run of cells with the same top and colour is one quad: a calm
  sea is a few quads) and put on the GPU by the main thread within a budget, **nearest-first** (the results carry their priority), so the hot circle is what is on the GPU. Tiles
  are kept while they might be wanted again, within a budget of vertices. While tiles are missing, every core but one of them makes tiles (lodWorkerCount).
* **A tile is made by all the cores at once.** A near tile of 32 x 32 exact columns costs about 28 ms of CPU (18 ms of *Direct* heights and the rest the mesh): the player is looking at
  the horizon while it is made. So a tile is cut into up to eight bands of rows, each given to a different worker (LodSurface::gridRows writes one band into the tile's grid), and the last
  band to finish meshes it (LodRenderer::request). The bands share nothing but the grid they write their own rows into (no lock in the work), and no row's height depends on another row
  (a column's guess is the height nodes' interpolation plus the correction made by the column before it in the same row), so a tile is the same tile whichever way it is split, whichever
  worker makes which band, and however many bands there are: a tile remade after the settings change does not move. In game one band job takes about 4 ms (11 LOD workers); the three
  circles make the far end cheap enough that the horizon is there almost at once. (The near, middle and far modes are all banded; the old whole-chunk mode's one-job rule is gone.)
* **Drawing.** A pass of its own between the sky and the chunks, with its own near and far plane (so the depth buffer stays precise to 130 000 blocks); then the depth is cleared and the chunks
  are drawn over it. The haze (fog) is stretched to the far end of the LODs while they are on. 12 bytes a vertex, all the tiles in a few big buffers (a buffer a tile would be thousands of
  allocations), one draw a tile, tiles outside the view skipped. Shaders: the lod program (src/vulkan/shaders/lod.vert and lod.frag are its Vulkan twins). Only worlds this client generates
  itself have LODs (not a server's).

Measured (hidden, 10 threads, `falcon_bench_chunks --lod-bench --threads 10`, tiles of 32 x 32 cells, seedgen + mesh): the **near** *Direct* 512/1024/2048/4096 = 1.6 / 2.8 / 5.5 /
10.8 s; the **middle** *Residual* 0.73 / 1.44 / 2.85 / 5.69 s; the **far** *Approximate* 0.13 / 0.26 / 0.52 / 1.04 s. In the game (`--bench 8`, LODs 256, render distance 8, 12
logical processors): 754 tiles loaded (4 building), 198 drawn, 5 levels, 66.6 MB, 4.0 ms a worker job, 0.4 ms of main-thread update. OpenGL and Vulkan draw the same picture (RMS 0.23
of 255). The tests: falcon_lod_tests (the mesher), falcon_worldgen_chunk_tests (the heights against real chunks); `falcon_bench_chunks --lod-bench --threads N` prints the cost and
the error of each way of getting a height, and the per-zone cost of 512 / 1024 / 2048 / 4096 tiles and their meshes.

## Video Settings > Developer

The Developer page is a panel rather than a list of options (the fifth page of Video Settings). GameSession keeps the last 600 frames (falcon/game/frame_stats.hpp): how long each
one took, start to start, and how much of it the main loop (client.cpp) saw go to the world's update (chunks, LODs, ticks), the world's drawing, and the HUD and the menus — whatever is
left of the frame is the display (vsync) or the frame rate cap. The page shows the average frame rate and its time, the 1% and 0.1% lows (the slow frames that are felt as stutter, not the
average), which of those tasks takes the most of an average frame, the LOD numbers (tiles drawn, loaded and building, levels, triangles, video memory, the main thread's own cost in
update and draw, the time one tile job takes and how many threads make them), the chunks (loaded, sections drawn, draw calls, jobs waiting), and the memory (the process, block data,
meshes, pictures, LOD tiles). **Highest FPS Test** applies `applyHighestFps` — every option at its least: render distance 2 and simulation 5 chunks, no LODs (their tiles go back to the
driver, the most memory a world holds), no clouds, no particles, flat lighting, no mipmaps, solid leaves, no shadows, no vignette, no view bobbing, no vsync and no frame rate cap — and
restarts the counts, so the numbers shown next are the highest frame rate that world can make. **Restore** (and Undo) put the options back as they were before the test. **Reset counts**
clears the averages without touching a setting.

## What an interface would have to cover (measured on the code, not guessed)

The renderer's whole dependence on OpenGL, counted in `src/` and `include/`:

| | |
|---|---|
| calls into OpenGL | 425, in 10 files: `world_renderer.cpp` 172, `panorama_renderer.cpp` 42, `texture.cpp` 35, `gui_renderer.cpp` 34, `shader.cpp` 29, `hand_renderer.cpp` 25, `texture_array.cpp` 20, `render_target.cpp` 20 |
| distinct functions | about 60 (no geometry shaders, no compute, no instancing, no tessellation, no multisampling) |
| shader programs | 6, all `#version 330 core`, embedded as strings (world, sky, selection lines, GUI, panorama + its blur, held item) |
| buffers | vertex, index (one shared quad index list), one big **arena** vertex buffer (`BufferSubData`, `CopyBufferSubData` to grow and compact it), dynamic and stream buffers |
| textures | 2D (GUI atlases, fonts), **2D array with mip levels** (block textures; mips are built on the CPU), **3D** (the carried-light volume, `R8`), **cube map** (panorama), render-target colour textures |
| render targets | two off-screen colour targets (the panorama blur), the window's back buffer, and a read-back of it (screenshots) |
| draws | `DrawArrays`, `DrawElements`, `DrawElementsBaseVertex` (one per visible section), `MultiDrawElementsIndirect` |
| state | blend with separate colour/alpha factors, depth test / mask / func, cull face / front face, scissor, viewport, clear |
| queries | GPU timer (`TIME_ELAPSED`), three in flight |

## What would still be worth doing

* **A real `RenderDevice` interface** (buffers, textures, samplers, render targets, pipelines, a command list; no GL enum above it), with the renderers ported to it one at a time. The
  Vulkan layer above makes this easier to judge than it was: its list of what the game really needs is the list of what the interface needs. It is the way to a Metal backend (macOS),
  and the way to a Vulkan path that is faster than "OpenGL's calls turned into Vulkan's": pipelines made ahead, one descriptor set per material, no tracking of OpenGL's state.
* **Metal** (macOS) with its own window code (`CAMetalLayer`).
