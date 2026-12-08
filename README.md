# Traveler — Custom ZD2 Filter Effect

A custom ZD2 effect for the **Zoom G3Xn** (and MS Plus) that emulates the
**Korg AX1500G "Traveler"** filter — an emulation of the Keio
Traveler F-1, the same LFO/filter engine Korg used on the MS20 / Polysix.
Cutoff is expression-pedal controllable, with resonance and an LFO sweep.

Built with the [thammer/stomphacks](https://github.com/thammer/stomphacks)
clean-room toolchain (manifest + C kernel → `.ZD2` + `.ZIC`). The DSP is a
TPT state-variable filter with LP/BP/HP taps with an optional LFO
wobble.

> **Status:** the effect sound is built, host-validated, and installed on a
> real G3Xn. See `notes/13-two-pi-fs-root-cause.md` for the final no-sound
> root cause (a 1000× `TWO_PI_FS` constant) — fixed and hardware-confirmed.

## The effect (5 knobs)

| Knob   | Range  | Maps to |
|--------|--------|---------|
| Cutoff | 0..100 | base cutoff 60 Hz .. 8 kHz (log). **Assign the expression pedal here.** |
| Res    | 0..100 | resonance Q 0.5 .. 10 |
| Mode   | 0..100 | filter type: LP / BP / HP (snaps to nearest) |
| Sweep  | 0..100 | LFO depth 0 .. ±2500 Hz (the "traveler" wobble) |
| Rate   | 0..100 | LFO rate 0.05 .. 8 Hz |

## Repository layout

```
effect/     traveler.c (C6000 kernel) + traveler_diag.c (diagnostic kernel)
            + manifest.msplus.json / manifest.g3xn.json / manifest.g3xn.diag.json
files/      built deliverables: files/g3xn/XXTRVL.ZD2, files/msplus/XXTRVL.ZD2 (+.ZIC),
            files/g3xn/XXDIAG.ZD2 (diagnostic variant)
build.sh        builds both targets with the stomphacks toolchain
build_diag.sh   builds the diagnostic kernel
test/       kernel_host_test.c (host-side DSP regression) + run_kernel_test.sh
notes/      design + hardware-debug history (00 overview → 13 root cause)
tools/      prototype_ms20.py (Python DSP prototype), retarget_g3xn.py,
            set_target.py, to_g3xn_format.py (header-only retargeting)
```

## Building

Requires the stomphacks toolchain (see
[thammer/stomphacks](https://github.com/thammer/stomphacks)) and the TI C6000
compiler:

```sh
# 1. fetch stomphacks and symlink it in (or clone into ./stomphacks)
git clone https://github.com/thammer/stomphacks ../stomphacks
ln -s ../stomphacks ./stomphacks

# 2. build (TI CGT v7.2.x)
ZOOM_TI_CGT=/path/to/ti-cgt-c6000 bash build.sh

# 3. host-side DSP regression (gcc only, no toolchain needed)
./test/run_kernel_test.sh
```

Outputs: `files/g3xn/XXTRVL.ZD2` (stock G3Xn layout) and
`files/msplus/XXTRVL.ZD2` (MS Plus layout).

## Installing on a pedal

Installing an effect is a two-step file operation on the pedal's file
system: upload the `.ZD2`, then add the effect to `FLST_SEQ.ZT2` and
re-upload it. **No `.ZIC` is needed for the G3Xn** — stock G3Xn effects
(533/533) carry their icon inside the `.ZD2`'s own `ICON` chunk, and the
stock G3Xn library ships zero companion `.ZIC` files. (`.ZIC` companions
belong to the MS Plus family; the `files/msplus/` variant keeps one.)

The companion repo **[jmatko/zoom-zt2-web](https://github.com/jmatko/zoom-zt2-web)**
contains the WebMIDI implementation of that protocol (the upload/download
web UI) plus the raw-device Python tools used to develop it.

## Notes index

| Note | What it is |
|------|------------|
| 00 | Project overview & progress log |
| 01 | Filter DSP design (biquad + LFO math) |
| 02 | Upload/install handoff (ZD2+ZIC+FLST_SEQ flow) |
| 03 | G3Xn compatibility: target bits, ZD2 vs PTCF schemes |
| 04 | G3Xn effect catalog & group bytes |
| 08 | Handoff: effect installs, no sound (old-kernel bug) |
| 09 | No-sound discovery: how a failing kernel mutes the whole chain |
| 10 | Diagnostic kernel design |
| 11 | Expression-pedal sweep: the missing ELF pedal flag |
| 12 | Hardware report: silent even when off |
| 13 | **Root cause: TWO_PI_FS 1000× too large (resolved)** |
| 15 | G3Xn ICON orientation: top-down + fix (hardware-confirmed) |
| 16 | **G3Xn needs no .ZIC; removed from files/g3xn** |

## License

MIT — see [LICENSE](LICENSE). The kernel is clean-room (no Zoom code);
the effect is built with the MIT-licensed
[thammer/stomphacks](https://github.com/thammer/stomphacks) toolchain
(build-time dependency, not included in this repo). Provenance and the
required copyright notices are recorded in
[THIRD_PARTY.md](THIRD_PARTY.md).