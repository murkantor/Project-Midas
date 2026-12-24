# The player's own fonts in place of the cart's (2026-12-22)

Read when touching `port/src/port_fonts.c`, `textrelated.c`'s glyph drawing, or the texrect path in
`port/fast3d/gfx_rect.inl`.

**What.** The cart has two Latin bitmap fonts: Zurich Bold (`fontZurichBold`, the large one) and Bank Gothic
(`fontBankGothic`, the small one). Put a TTF or OTF of either in `Data/Textures/Base/Font/` and the game draws that
instead. Both typefaces are licensed: **never commit or package a font file.**

- The file is found by name: any `.ttf` / `.otf` / `.ttc` holding "zurich", and one holding "bank" (any case). With
  several, a "bold" / "bd" Zurich and a "medium" / "md" Bank Gothic win, then the shortest name.
- No file, an unreadable file, or a character the file lacks: the cart's own glyph. Read once per run.
- **HD Font** (`[display] hd_font`, default on; Video > HD, and the watch's Video page) switches between the files
  and the cart's letters at once.
- `GE_NOFONTS=1` = the cart's fonts, for an A/B. The log says `ge: fonts: ...` for each font.

**How.** Pictures only. Widths, baselines and kerning stay the cart's, so text layout and word wrap are
untouched.
- `portFontFit` (main thread, from `load_font_tables`) fits the outlines to the cart's glyphs: one vertical scale and
  baseline per font (least squares over letters and digits), one horizontal scale (median), each glyph centred on the
  cart glyph's ink and squeezed only if it would run over half a texel past its cell. 8 texels per cart texel, with a
  clear 2-texel margin. The result is a numbered set, never changed or freed (the render thread reads it unlocked).
- `textrelated.c` tags each glyph: G_NOOP `0x47`, set << 16 | character << 8 | 1.
- `import_texture` uploads that picture under its own cache key; `gfx_dp_texture_rectangle` grows the rect by the
  margin and rescales the UVs. Such rects are always true bilinear and mipmapped, whatever `filter_2d` and
  `filtering` say (`gfx_sampler_smooth`): the three-point filter left dots along the letters' edges.

- **Outlines.** The cart outlines text with copies shifted one pixel, which leaves stripes when a stroke is thinner
  than a pixel (Murk 2026-12-22). Each letter also gets an outline picture (`fontOutline`: grown one cart texel, round
  pen), tagged with character bit `0x80` and drawn once. `textRenderGlyphOutlined` uses it, and `portTextOutline`
  (names, kill feed, chat; the four copies when no font file is there).

**Gotchas.** The game's `include/math.h` and `string.h` lack `floor`, `ceil`, `strrchr`..., and game files compile
with `-w`: an undeclared one silently returns an int. stb_truetype does not check offsets inside a font file, so only
use font files you trust; never load one from somebody you do not know.

**Limits.** Japanese glyphs and lettering inside pictures (OHMSS, stamps, logos) are not replaced.

**Status.** Captured off-screen in the Linux build (GL and SDL_GPU; `filter_2d` 0 and 1; three-point): options,
briefing, multiplayer options, sideways tabs, ammo counter, kill feed. Windows: Murk in game 2026-12-22, "looks great".
Not specifically checked: split screen.
