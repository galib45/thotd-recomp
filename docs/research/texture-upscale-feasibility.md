# Texture upscaling: feasibility and plan

Status: **research only.** The asset counts below were re-measured by parsing the shipped
data; the runtime pipeline was read in the lifted code. No game code, launcher code or
generated code was changed for this topic. The game was not run for this document.

The question: can *The House of the Dead*'s sprites and textures be upscaled offline by a
program, so that the launcher can produce higher-resolution assets during setup?

Short answer:

- **Yes for the 84 texture pages the 3D meshes use (pages 512-595).** The launcher can
  upscale them into a cache that the host `Nx` renderer reads. No game data or lifted code
  needs to change.
- **No for the game's own 1x renderer.** Its page arena, sampler and UV metadata are
  hard-wired to 256x256 pages.
- **Not part of the first target: sprites (pages 1-337).** The 2D art is authored at 1x;
  sprite rectangles cross page boundaries, and the native renderer already draws the 2D at
  N x from those 1x pages. Upscaling them would only help if the sprite blitter's page
  stepping also changed.

The workload is therefore **84 pages, not 421**, and the payoff is native-`Nx` 3D detail.

---

## 1. What the art is

All texture pixels live in one bank per stage set, `art/stage1/creature/*.vmc`. There is no
creature folder under stages 2-6: one bank is shared by every stage.

| File | Size | Pages | Storage | Notes |
|---|---:|---:|---|---|
| `bigger.vmc` | 55,211,636 B | 421 | 421 `BODY` chunks, uncompressed | Raw authored RGB555 pages |
| `texture.vmc` | 55,211,636 B | 421 | 421 `BODY` chunks, uncompressed | **Equal to `b_red.vmc` page-for-page** |
| `b_blue.vmc` | 7,509,599 B | 421 | 421 `PACK` chunks | Processed + blood tint |
| `b_green.vmc` | 7,509,852 B | 421 | 421 `PACK` chunks | Processed + blood tint |
| `b_purpl.vmc` | 7,510,462 B | 421 | 421 `PACK` chunks | Processed + blood tint |
| `b_red.vmc` | 7,508,229 B | 421 | 421 `PACK` chunks | Processed, red (default?) |
| `b_yello.vmc` | 7,509,160 B | 421 | 421 `PACK` chunks | Processed + blood tint |

Every page is **256x256 RGB555**: a 0x40-byte VVTP header (page id, width, height, flags,
`0x7C00`/`0x03E0`/`0x001F` masks) followed by 131,072 bytes of pixels. Bit 15 is the
opaque/colour flag: 75.7% of pixels in `bigger.vmc` have it set; the rest are mostly
`0x0000` background.

### 1.1 The page map is exactly sprites + meshes

The bank holds **421 pages with a single 174-page gap**:

| Page IDs | Count | Used by |
|---|---:|---|
| 1-337 | 337 | Sprites, HUD, menus, title, cut-scene 2D art |
| 338-511 | 0 | **Absent from the bank** |
| 512-595 | 84 | 3D mesh textures (world and creatures) |

This was measured on `bigger.vmc`: the bank contains every id 1-337 and 512-595 and no id in
338-511. The six `B_*`/`texture` banks have the same 421 page ids.

### 1.2 Meshes use only 84 pages

I parsed every mesh bank (`art/stage*/world/world*.rbh`, `art/stage1/creature/creat1.rbh`
and `creat2.rbh`) and collected every textured primitive's page id:

- **84 distinct pages, 512-595, all of them used.**
- **No textured primitive uses a page outside 512-595.**
- The largest mesh UV is **254.001** (a float32 round-off; nominal 254.0). Every mesh UV is
  inside a single 256x256 page. There are no multi-page mesh UVs.
- Total textured primitives: 113,715 across the eight mesh banks.

This is the decisive number: an offline upscale of the 3D art touches 84 pages, not 421.

### 1.3 Sprites are rectangular, page-crossing atlases

`sprite/spr.rbh` describes **1,639 sprites and 2,436 frames** on pages **1-337**. All frames
carry `flags = 1`. The largest observed rectangle is **256x257** (coordinate extent; `u1`/`v1`
appear to be exclusive), but large sprites are stored as several frames across a page strip.
For example, sprite 0's three frames name pages 1, 2 and 3 with u extents 0-130, 130-385 and
385-640. So sprite rectangles are **not page-local**: the page id is a base and the rect can
run past 255. That is why resizing a sprite page would also need the sprite blitter's page
stepping changed.

### 1.4 Palettes and the `.tbl` look-up

- `stageN.pal` is 1,024 bytes (256 `PALETTEENTRY`). The first entry is magenta. The four
  stage palettes differ on **253-254 of 256 entries**.
- `stageN.tbl` is 65,536 bytes. Every one of the 32,768 RGB555 values with bit 15 set maps to
  an index in **1-254**; every value without bit 15 maps to **0**. So the `.tbl` is not just
  an exact-match table: it is a **complete RGB555 -> palette-index quantiser** for the stage
  palette.

Examples measured: `tbl[0] = 0`, `tbl[0x8000] = 1`, `tbl[0x8421] = 3`, `tbl[0xFC1F] = 195`.
Palette index 0 is magenta and is the transparent sentinel; index 3 is near-black (7,8,6).

---

## 2. How the game uses a page at run time (read)

Evidence from `src/recomp/gen/`:

| Step | Address / function | What it does |
|---|---|---|
| Remap | `sub_0041A220` (`GenerateTextures`) | Builds the bank the renderer uses. `0x0000` and `0x8000` -> `0x8421`; `0x03E0`, `0x83E0`, `0x7C1F`, `0xFC1F` -> `0`; everything else unchanged. |
| Page load | `sub_0057DA58` | Reads each page, then calls `sub_0058C268(dest8, src16, tbl, w, h)`. |
| 8-bit conversion | `sub_0058C268` | `dest8[i] = tbl[src16[i]]`, using the 64 KB table at `0xC64CA4`. |
| Arena | `0x0057DAB7` | Destination slot = `[0x12E27D4] + (page << 16)`. |
| Arena slot | same | **64 KB per page**, i.e. exactly 256x256 8-bit. |
| Sampling | `0x005882A9` and neighbours | Texture span/UV code uses `0x100` (256) as the page row width (for example `0x100 - x` at `0x005882A9`); the host sampler wraps with `& 255`. |
| Current host sampler | `src/linux/nxrender.c` | `page = [0x12E27D4] + (id << 16)`, `texel = page[(v & 255) * 256 + (u & 255)]`. |

The remap is deterministic and easy to reproduce offline. It was verified that applying it
to every page of `bigger.vmc` gives **exactly `b_red.vmc`** (0 differing pages of 421), and
`texture.vmc` is equal to `b_red.vmc`. So the raw bank and the processed bank describe the
same art; the processed bank is just the remapped form.

---

## 3. Why the original engine cannot host 512x512 pages

All four points must change together, and every one is game code or data:

1. **Arena slot size.** `[0x12E27D4] + (page << 16)` reserves 64 KB per page. A 512x512
   8-bit page is 256 KB; a 4x page is 1 MB. The `page << 16` shift appears at every page
   access, not just the loader.
2. **The loader and converter.** The converter takes width/height, but every page is copied
   into a 64 KB slot; a 512x512 8-bit page would not fit. The loader and arena would need
   larger slots and offsets.
3. **The sampler.** The span code uses `0x100` as the page width; the host sampler hard-codes
   `& 255` / `* 256`. A 2x page needs `& 511` / `* 512`, and UVs must be scaled.
4. **UV metadata.** Mesh UVs are pixel coordinates (0-254). Doubling them is simple, but
   sprite frames are not page-local and can run to 640, so they cannot be resized without
   changing the blitter's page stepping.

The game's own 640x480 picture also has no room for the extra detail: its 3D rasteriser
writes 1x pixels. Larger pages alone would just be sampled more sparsely.

**Conclusion:** do not feed upscaled pages into the game's 1x path. Keep 256x256 pages there
and give the upscaled pages only to the host `Nx` renderer.

---

## 4. The target: 84 mesh pages for the host Nx renderer

The native renderer (`src/linux/nxrender.c`, `THOTD_NATIVE=2..4`) already intercepts every
3D polygon, samples the game's texture page, and rasterises at N x. It is the natural
consumer.

What it needs:

- a cache of pages 512-595 at N x;
- a page lookup that prefers the cache for those ids and falls back to the game's 256x256
  pages for everything else (the 2D/sprite polygons still use pages 1-337);
- UV scaling by N;
- a sampler stride of `N * 256` and a wrap mask of `N * 256 - 1`;
- the same index-0 transparency test (`mode & 0x400`).

Mesh UVs max 254, so doubling them stays below 508 and never wraps a 512-wide page. There
are no multi-page mesh UVs, so no atlas stitching is needed.

The 2D polygons (title logo, text, HUD) go through the same writers and are drawn at N x,
but they sample the 1x sprite pages, so a 3D-page cache gives them no extra detail. Upscaling
those pages is a separate job (their rectangles cross pages).

---

## 5. Upscaling options

The art is 1998 pre-rendered/photographic texture work (faces, walls, gore), not flat
pixel-art. That rules out the pixel-art upscalers as a default.

| Method | Quality on this art | Cost | Verdict |
|---|---|---|---|
| Nearest 2x | No new detail; same as presenter scaling | Trivial | Reject |
| Bilinear / bicubic | Softer, no invented detail | Trivial | Acceptable fallback |
| **Lanczos3 + light unsharp** | Crisp edges, preserves authored colours, deterministic | Small C code, no dependencies | **Recommended default** |
| xBRZ / HQx | Designed for flat-colour pixel art; smears photographic detail, halos at key edges | Moderate | Not for 3D pages; possible for font/HUD later |
| ML (Real-ESRGAN, waifu2x) | Best perceived detail on faces and CG; can hallucinate faces/gore | ONNX/PyTorch runtime, model licence, minutes of CPU | Optional "quality" mode |

Notes:

- **Lanczos3** is a standard separable resampler. A light unsharp pass after it counters the
  softening that any resampler gives. It has no model, no network and no licence issue, and
  its output is reproducible.
- **xBR/HQx** assume hard colour edges and large flat regions; on a 256x256 wall or a face
  they invent contours. They are a poor fit for the mesh pages.
- **ML** is the only option that adds plausible detail at 4x, but it must be optional: it is
  slower, larger, and its hallucinations are a matter of taste. Model licences differ
  (Real-ESRGAN and waifu2x are commonly permissive, but check the exact model and runtime
  before bundling; some xBR/HQx implementations are copyleft).
- **Scale factor** should be a parameter from the start. 2x is the default; 3x and 4x use the
  same code. At 4x, Lanczos output may look soft; that is where ML matters.

### 5.1 Transparency is part of the filter

The chroma keys must be handled before resampling, not after:

1. Remap `bigger.vmc` to the runtime form (`0xFC1F`, `0x7C1F`, `0x03E0`, `0x83E0` -> 0;
   `0x0000`/`0x8000` -> `0x8421`). After this, **0 means transparent** and everything else is
   opaque, exactly as `tbl[0] = 0` expects.
2. Resample the colour and the 1-bit mask **premultiplied**, then unpremultiply. Do not let
   Lanczos blend the magenta key into neighbouring texels.
3. Threshold the resampled alpha (for example 50%) back to a binary mask. The renderer's
   transparent test is `index == 0`, so partial alpha would need a renderer change and is not
   worth it for this art.

The reference project's decoder treats `0x0000` and `0x8421` as transparent. That is **not**
what the runtime does: `0x8421` maps to index 3 (near-black, opaque). Follow the lifted code,
not the reference, or the cache will develop transparent holes in textured walls.

### 5.2 Colour domain and palette

Upscaling must happen in **RGB**, never in the 8-bit index domain: neighbouring palette
indices are not neighbouring colours, and the palettes differ per stage.

The cache should therefore stay palette-independent. Two viable forms:

- **RGB555 with bit 15 as the opaque flag** (0 = transparent). This is the original format,
  compact, and converts to indices with the existing `.tbl` in one lookup per texel.
- RGBA8. Larger, but easier if the renderer later moves to RGBA output.

Recommendation: **RGB555 + binary mask**. At load time, convert each cached page to 8-bit
indices with the **current stage's `.tbl`**, exactly as `sub_0058C268` does. Because `.tbl`
is a complete RGB555 -> index quantiser, no nearest-palette search is needed: quantise the
upscaled colour to 15 bits (plus bit 15), then `tbl[value]`.

The conversion must be redone when the stage palette/table changes, because the same 3D
pages are reused across stages with different palettes. The cost is small (84 x 262k lookups
at 2x, roughly tens of milliseconds), and stage loads are infrequent. Alternatively, convert
one page lazily on first use and keep a generation number for the current `.tbl`.

---

## 6. Blood variants

The five `B_*` banks differ from each other on **38 pages**; **36 of those are in 512-595**
(the other two are sprite pages 219 and 220). The remaining 48 of the 84 3D pages are
identical across variants. On those 36 pages the tint changes **309,136 pixels** per variant.

`bigger.vmc` differs from every processed bank on 412 pages, but that is the
`GenerateTextures` remap, not art: remapping `bigger.vmc` reproduces `b_red.vmc` exactly.
`texture.vmc` is a duplicate of `b_red.vmc`.

Scope options:

- **MVP: default bank only.** Upscale `bigger.vmc` + remap. This matches the red/default
  variant and needs no PACK/LZ decompressor. Other variants would show red blood on 36
  pages.
- **Full: per-variant cache.** Upscale the 84 pages of each of the six distinct banks
  (`bigger` plus the five `B_*`; `texture.vmc` duplicates `b_red`), deduplicating identical
  pages by hash. Unique pages: **84 + 5 x 36 = 264**.
- **Middle: base + variant deltas.** Cache the 84 base pages and 36 delta pages per variant,
  then assemble at load. Same 264 unique images, more code.

Open question: **how the host learns which variant the game loaded.** The exe contains all
seven bank names. The host can hook the file open, read the same game setting, or let the
launcher ask. Until that is traced, treat variants as a phase 2 feature.

---

## 7. Launcher integration

The launcher already has a six-step recompile pipeline in `src/launcher/pipeline.c`
(extract, patch, scan, lift, configure, build) and a separate launch job. Upscaling belongs
**after extraction** and **before launch**, not in the build:

```
Step 1/7  extract game files
Step 2/7  upscale 3D textures (one time, cached)   <-- new
Step 3/7  patch exe
...
```

Design:

- **Do not modify the `.vmc` files.** Write a separate cache directory.
- **Input:** `<game>/art/stage1/creature/bigger.vmc` for the base (uncompressed `BODY`
  chunks; no PIFF PACK/LZ needed). Variants add the `B_*` banks later.
- **Output:** `<cache>/<N>x/<bank>/page_####.bin` plus `manifest.json`. Each page is
  `N*256` square RGB555 with bit 15 as opaque.
- **Cache location:** a generated folder inside the game tree, for example
  `<game>/art/upscaled/<N>x/`, or a project-level cache. The game tree is simplest because
  the host already knows the exe path; it must be gitignored and never committed. The
  launcher's log should say where it wrote it.
- **Invalidation:** the manifest records the source file hashes, factor, filter, tool version
  and page list. Regenerate only when any of them changes.
- **Failure is non-fatal:** if upscaling fails or the cache is missing, the game runs with
  1x textures (current behaviour).
- **Only run when the native renderer will use it.** With `THOTD_NATIVE` unset/1, skip the
  step entirely; there is no point paying for a cache the 1x path cannot sample.
- **Tool shape:** a small C module shared by the launcher and a standalone CLI
  (`src/common/upscale.c` + `tools/upscale_textures`). The launcher calls it on the worker
  thread, so the existing progress/log UI works and there is no new runtime dependency. A
  Python prototype is fine for evaluation, but the shipped path should not need Pillow,
  PyTorch or a network fetch.
- **Windows:** the same C module compiles under the Windows build. It is local file I/O and
  CPU code, so there is no DirectDraw/native32 involvement. It will be compile-checked only
  until the Windows build is run.

The cache contains derivative game art. It must stay out of git and out of any release, like
`game/`, `work/` and `src/recomp/gen/`.

---

## 8. Renderer changes (`src/linux/nxrender.c`)

The current sampler is:

```c
page = ADDR(MEM32(0x12E27D4) + (p->page << 16));
val  = page[(ffloor(v) & 255) * 256 + (ffloor(u) & 255)];
```

With a cache:

- load the manifest once, keep an array of 8-bit `N*256` square pages for ids 512-595;
- for a cached page, sample `cache[page][(v*N & (N*256-1)) * (N*256) + (u*N & (N*256-1))]`;
- for other pages, keep the existing path unchanged;
- build the 8-bit cache pages from RGB555 with the current `.tbl` (see 5.2);
- keep the `mode & 0x400` / `index == 0` transparency test;
- optional: bilinear sampling from the upscaled page. Nearest sampling of a Lanczos-upscaled
  page is already close to "bilinear of the original" and avoids extra blur.

No pcrecomp change and no re-lift. The game's own 640x480 frame is still produced; the
native picture is drawn over it as today.

---

## 9. Size and cost

Assuming only the 84 mesh pages:

| Cache | Per page | 84 pages (base) | 264 pages (all variants) |
|---|---:|---:|---:|
| 2x indexed (8-bit) | 262,144 B | 21.0 MiB | 66.0 MiB |
| 2x RGB555 | 524,288 B | 42.0 MiB | 132.0 MiB |
| 2x RGBA8 | 1,048,576 B | 84.0 MiB | 264.0 MiB |
| 3x indexed | 589,824 B | 47.3 MiB | 148.5 MiB |
| 4x indexed | 1,048,576 B | 84.0 MiB | 264.0 MiB |
| 4x RGB555 | 2,097,152 B | 168.0 MiB | 528.0 MiB |
| 4x RGBA8 | 4,194,304 B | 336.0 MiB | 1,056.0 MiB |

For comparison, upscaling the whole 421-page bank at 2x indexed would be **105 MiB** (and
421 MiB at 4x), for pages the native path either does not use or cannot sample.

Runtime:

- **Upscale time:** Lanczos3 in C should be around a second or less for 84 pages on a
  modern CPU (needs a measurement; the operation is a separable pass over 22M output texels
  at 2x). ML is minutes, not seconds, and should be measured on the target machine.
- **Load time:** 42 MiB of RGB555 at 2x (66 MiB if stored as 8-bit indexed for all variants).
  Sequential reads plus a `.tbl` pass; expect tens to a few hundred milliseconds, not seconds.
- **Memory:** 21 MiB of indexed pages at 2x, 84 MiB at 4x, plus the RGB555 source during
  conversion.
- **Render cost:** unchanged pixel count. The sampler uses a different stride; no extra work
  beyond the N x rasteriser's existing cost.

Disk can be reduced with a simple container (one file per bank + offsets) or a compressed
format, but raw pages are the simplest first version and the sizes above are manageable.

---

## 10. Verification plan

Use the existing deterministic harness (`tools/replays/title_to_gameplay.txt`,
`THOTD_DUMP`, `tools/frame_diff.py`):

1. **1x regression:** the native renderer with the cache but factor 1, or with the cache
   disabled, must match the current 1x frames. The cache must not change anything when not
   sampled.
2. **2x visual A/B:** capture the same replay at 1x and 2x; compare the 2x native picture
   against a 2x nearest/bilinear enlargement of the 1x picture. Look for texture detail on
   faces, walls and gore, and for new artefacts.
3. **Seams:** adjacent polygons that share a page must not show UV seams. Doubling UVs is
   uniform, so any seam points to a missed UV path.
4. **Transparency:** railings, trees, blood decals and glass. Magenta fringes mean the alpha
   handling is wrong.
5. **Palette changes:** stage transitions, fades and the pause/menu palette. The cache is
   RGB555, so the 8-bit conversion must follow the current `.tbl`.
6. **Variants:** if implemented, each blood variant must show its own tint on the 36 pages.
7. **Performance:** frame time at 2x with the cache versus without; cache load time; memory.
8. **Windows:** compile only until the Windows build is run on a real machine.

The maintainer must look at the 2x picture before the default changes. "More detail" is a
visual judgement, and ML output especially needs approval.

---

## 11. Risks and open questions

- **The 2D gains no detail.** The native renderer draws the 2D at N x from its 1x pages; the
  cache only feeds 3D pages. Sprite pages are page-crossing atlases, so upscaling them is a
  separate job. Anyone expecting upscaled HUD/menus is expecting more than this plan
  delivers.
- **Bank selection.** How the game chooses `texture.VMC` versus `B_*.VMC` is not traced.
  Base-only is safe; full variant support needs that answer.
- **`.tbl` is palette-specific.** Converting the cache at load is correct only if the table
  in `0xC64CA4` is the one the stage uses. It is, on the paths read so far; verify at stage
  transitions.
- **Transparency semantics.** The runtime's `0x8421` is opaque index 3, despite the
  reference decoder treating it as transparent. The offline tool must follow the runtime.
- **ML licensing and reproducibility.** Models, runtimes and licences vary; do not bundle one
  without checking. ML output is also not deterministic across versions/backends.
- **Art quality is subjective.** Lanczos is a safe default; xBR/HQx are the wrong tool for
  this art; ML is a taste decision.
- **The cache is derivative art.** Never commit or ship it. It also grows with factor and
  variants; budget the disk.
- **Windows is unverified.** The upscaler is portable C, but the Windows build has never been
  run (see `AGENTS.md`).

---

## 12. Recommendation

Proceed in this order:

1. **Prototype the filter offline** on a handful of pages (a face, a wall, a gore decal, a
   transparency-heavy page) at 2x with Lanczos3 and one ML model. Put the pictures side by
   side for the maintainer. This is a day's work and decides the default.
2. **Implement the 2x Lanczos cache** for `bigger.vmc` pages 512-595, RGB555 with the
   runtime remap and binary transparency. Verify that remap(bigger) == b_red on the 84
   pages (already true for all 421).
3. **Wire the cache into `nxrender.c`** behind the existing `THOTD_NATIVE` path; keep 1x
   fallback for pages outside the cache. No pcrecomp change, no re-lift.
4. **Add the launcher step** after extraction, gated on native rendering, with a manifest and
   hash invalidation. Estimate under a minute for Lanczos.
5. **Then decide** on 3x/4x and blood variants. Variants need the bank-selection answer;
   4x needs a quality check (Lanczos may be too soft, which is where ML earns its cost).

Do not attempt to put larger pages into the game's own 1x renderer. The arena, the sampler
and the UV metadata all assume 256x256, and the native renderer is the only consumer that
can use the extra resolution.

---

## 13. Evidence log

**Run (parsers over the shipped data, this session):**

- VVTP pages: `bigger.vmc` = 421 pages, all 256x256, ids 1-595 with 338-511 absent.
- Mesh banks: 84 distinct textured pages, all 512-595, all used, max UV 254.001.
- Sprites: 1,639 sprites / 2,436 frames, pages 1-337, all flags 1, max rect 256x257.
- Palettes: 1,024 B each; stage1 differs from stage2/3 on 253 entries, from stage4 on 254.
- `.tbl`: 32,768 high-half values map to 1-254; low half maps to 0.
- Remap: `remap(bigger.vmc)` equals `b_red.vmc` on all 421 pages; `texture.vmc` equals
  `b_red.vmc` on all 421 pages.
- Variants: 38 differing pages between any two variants; 36 in 512-595; 309,136 changed
  pixels per variant there; `bigger` vs processed differs on 412 pages.

**Read (lifted code, addresses as the lifter writes them):**

- `sub_0041A220` (`0x0041A2F9`-`0x0041A326`): key remap.
- `sub_0057DA58` (`0x0057DAB7`): `[0x12E27D4] + (page << 16)`; `.tbl` at `0xC64CA4`.
- `sub_0058C268`: RGB555 -> 8-bit through `tbl`.
- `0x005882A9`: `0x100` page-width arithmetic in the span/sampler setup.
- `src/linux/nxrender.c`: current `page << 16`, `* 256`, `& 255` sampling.
- `src/launcher/pipeline.c`: the six-step recompile pipeline and the launch job.

**Not run:** the game, the native renderer with an upscaled cache, the launcher, and the
Windows build. No repository code was changed for this document.
