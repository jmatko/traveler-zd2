# 16 — G3Xn needs no .ZIC; removed from files/g3xn (2026-12-08)

Hardware report: the filter effect installs and sounds correct on the G3Xn,
but a `.ZIC` uploaded alongside it does not work — the device ends up with
exactly one `.ZIC` that the web UI labels "(protected)" while other `.ZIC`s
are not labelled. This note records why the `.ZIC` was dropped from the
G3Xn deliverables.

## Findings

- **The icon is already embedded in the `.ZD2`.** Stock G3Xn effects carry
  their icon in the ZD2's own `ICON` chunk (182-B 1-bpp BMP at offset 128,
  pixels at 198) — see `15-icon-orientation.md` for the exact byte map. Our
  `XXTRVL.ZD2` and `XXLAD2.ZD2` have the identical layout.
- **Stock G3Xn ships zero companion `.ZIC` files.** Of 533 stock `.ZD2` in
  the GL cache, every G3Xn-style effect (182-B ICON) has its icon inside the
  ZD2; the ~294 `.ZIC` files in `GL/ZIC/` are `ZBMP` multi-frame icons for
  the **MS family** screens, not G3Xn.
- **The "(protected)" label is our own UI guard, not a pedal error.**
  `zoom-zt2-web/index.html` `isProtected()` tags `.ZT2` / `FLST_SEQ` /
  `.ZIR` / `.ZIC` / `.ZDL` as protected system files and disables their
  delete checkbox. A stray uploaded `.ZIC` is therefore undeletable from the
  UI by design. It is harmless (the G3Xn ignores it) but useless.

## Change

- `files/g3xn/XXTRVL.ZIC` removed from the repo (same for `ladder-zd2`:
  `files/g3xn/XXLAD2.ZIC`).
- `build.sh` no longer copies the `.ZIC` into `files/g3xn/`. The MS Plus
  variant keeps its `.ZIC` — that family genuinely uses companion ZIC files.
- Upload flow for G3Xn: upload the `.ZD2`, add it to `FLST_SEQ.ZT2`, done.
  No companion file.

## Open

- The web tool (`zoom-zt2-web`) still offers ".ZD2 + .ZIC" upload and the
  pedal pairs files by stem; that flow is only meaningful for MS Plus. The
  G3Xn path is `.ZD2`-only.
