# 15 — G3Xn ICON orientation: root cause + fix (2026-12-08)

The handoff note (08) listed "missing icon" as an open question with cause
unknown. This note resolves the icon *rendering* question. (Whether the pedal
displays the embedded ICON at all is still a separate, unverified question —
see "Open" below.)

## What the G3Xn does with the ICON section

- The embedded `ICON` chunk is a **182-byte 1-bpp BMP** (23×30, 4-byte row
  stride, 120 pixel bytes). Stock G3Xn icons use exactly this shape
  (24×30 / 23×30 / 22×30). Our 23×30 is a valid stock size.
- **Row order is top-down.** Verified across **174/174** stock G3Xn icons:
  stored row 0 is the display **top**. Evidence:
  - 121/174 icons show the top-down signature (row 0 sparse, rows 1–2 fuller),
    **0** show the bottom-up signature, 53 are ambiguous/symmetric.
  - ACOSIM_130 rendered top-down shows its label near the bottom band
    (rows 20–24), matching how the effect name sits on the real pedal.
- **Polarity: bit = 1 → white/background, bit = 0 → black/drawn.** Confirmed
  from the palette (entry0 `00 00 00 00` = black, entry1 `ff ff ff 00` = white)
  and from raw-bit dumps: stock border/text ink is bit 0, pedal body is bit 1.
  168/174 stock icons have all four outer corners bit = 1.

## The bug (now fixed)

`tools/to_g3xn_format.py::make_icon_bmp()` wrote the rows **bottom-up**
(`for y in range(H-1,-1,-1)`). Because the pedal reads top-down, both the
Traveler and Ladder icons rendered **upside-down** (display strip and label at
the bottom). A second, cosmetic bug: `build.sh` never passed `--label`, so both
icons showed the converter default **"TRVL"** and were pixel-identical.

## The fix

- `make_icon_bmp()` now writes rows top-down (`for y in range(H)`). Polarity is
  unchanged (it was already correct).
- Added `D`, `E`, `B` to the 3×5 `FONT` table; `build.sh` now passes
  `--label LADR` for Ladder. Traveler keeps `TRVL`.
- Regenerated `files/g3xn/XXTRVL.ZD2` (and the Ladder repo's `XXLAD2.ZD2`) with
  the converter (idempotent — ELF/params/other chunks stay byte-identical). Only
  the **120 ICON pixel bytes @ offset 198 (0xC6)** and the **CRC @ offset 8**
  changed.
  - Traveler new CRC `0x8e361d2e` (was `0x593c9c2e`).
  - Ladder new CRC `0x9b066966` (was `0x01a799ed`).

## Exact ICON byte map (identical in both files, offsets from ZD2 start)

- `ICON` tag @ 128 (0x80); length u32 @ 132 = 182 (0xB6); BMP starts @ 136.
- BMP: `'BM'` @ 136; filesize u32 @ 140 = 182; reserved @ 144 = 0;
  pixel-offset u32 @ 146 = 62 (0x3E).
- DIB @ 150: hdrsize = 40; width i32 @ 154 = 23; height i32 @ 158 = 30;
  planes u16 @ 162 = 1; bpp u16 @ 164 = 1; comp @ 166 = 0; imgsize u32 @ 170 =
  120 (0x78); xppm @ 174 = 2835; yppm @ 178 = 2835; clrused @ 182 = 0;
  clrimp @ 186 = 0.
- Palette @ 190 (8 B): `00 00 00 00`, `ff ff ff 00`.
- **Pixels @ 198 (0xC6)** — 120 B = 30 rows × 4 B, top-down. This is the only
  region the fix touches (plus the CRC @ 8).

## Note on the stock "label" band

Stock icons do **not** render crisp readable text. The label band (rows ~20–24)
is dither/texture — e.g. ACOSIM's band is three identical rounded blobs, and
160_COMP's is a diagonal dither, not legible glyphs. Our crisp 3×5 text label is
therefore *clearer* than stock, not wrong. It is cosmetic; the load-bearing fix
is the row order.

## Open

- Still unverified on hardware: whether the G3Xn UI actually displays the
  embedded ICON (the pedal ships **no .ZIC** — 533 stock .ZD2, 0 .ZIC — so the
  ICON section is the only icon source). The web tool's ".ZIC companion" comment
  is contradicted by this. Next hardware step: install the rebuilt file and
  confirm the icon now appears right-side-up with the correct label.
