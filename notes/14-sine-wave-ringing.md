# 14 — The endless sine wave: why the TPT SVF rewrite failed, and the RBJ revert

## Symptom (user report, after 02f2441 / 39d99f7)

> "the effect sound decent before - but just awful now. It's got constant
> overwhelming sin wave tied to pedal position, w/ a bit of dirty sound
> going thru."

Two facts pin the diagnosis:

1. **"Tied to pedal position"** — the ringing frequency follows the cutoff,
   i.e. the expression pedal. A self-oscillation whose frequency is set by
   the filter coefficients.
2. **"A bit of dirty sound going thru"** — the dry guitar path is still
   present (bypass crossfade), but drowned by the oscillation.

## Root cause

The 1.10 multimode rewrite (02f2441) replaced the proven RBJ biquad with a
TPT (trapezoidal) state-variable filter core. Numerical analysis of the
resulting difference equation:

- **v2-first update order** (what shipped): the feedback denominator
  `1 + b1·z⁻¹ + z⁻²` with `b1 = a2² + a1·a2 − 2` puts the poles **exactly
  on the unit circle (|z| = 1.000000) for every Q** tested (0.5, 0.707, 1,
  2, 10 at fc = 60 Hz). An undamped resonator. Measured LP response at
  fc = 1 kHz, Q = 0.707: 100 Hz +0.0 dB, 1 kHz +4.6 dB, 2 kHz **+14.5 dB**,
  5 kHz −7.6 dB. Any excitation (guitar pick transient, DC step, even the
  block-coefficient update itself) rings forever at fc. That is exactly
  "constant overwhelming sine tied to pedal position".
- **v1-first update order** (the "textbook" Zavalishin ordering): stable,
  but trapezoidal warping compresses the resonance so badly that Q = 10
  peaks at only **+1.2 dB at 350 Hz** instead of a proper peak at fc. The
  Res knob becomes useless.

Neither variant is shippable. The 39d99f7 fix (`g = tan(w0/2)` instead of
`g = tan(w0/2)/Q`) corrected a coefficient bug but could not fix the
architecture: the poles were on the stability boundary regardless.

## Fix: revert to the RBJ biquad core (d4a9307)

The kernel the user called "decent" (4551b6f) is an RBJ cookbook biquad,
which is unconditionally stable for Q < ~100 at 44.1 kHz and gives an exact
resonance peak at fc. It is restored, extended to multimode via the
constant-peak-gain numerator family:

| mode | b0 | b1 | b2 | denominator (all modes) |
|------|----|----|----|------------------------|
| LP   | (1−cos w0)/2 | 1−cos w0 | (1−cos w0)/2 | 1 + α, −2cos w0, 1−α |
| BP   | α | 0 | −α | α = sin(w0)/(2Q) |
| HP   | (1+cos w0)/2 | −(1+cos w0) | (1+cos w0)/2 | |

State layout returns to the 4551b6f arrangement (48 bytes, guard word 12):
`x1/x2/y1/y2` per channel, then `fc`, `phase`. Mode knob keeps its 3
detents (LP/BP/HP), snap `m = clamp(tMode*2 + 0.5, 0, 2)`.

## Why the tests didn't catch it

`test/kernel_host_test.c` checked *values* (bypass passthrough, bounded
output, gross frequency separation) but never the filter *shape* or
stability from silence. Added in d4a9307:

- **Test 7**: silent input for 100k blocks at max resonance, every mode —
  output must stay exactly 0.0 (catches undamped self-oscillation).
- **Test 8**: LP frequency-shape regression — passband flat, −3 dB at
  cutoff, stopband < 5%, resonance peak > 2× at max Res, and a burst-then-
  silence transient-decay check (tail energy < 0.1% of burst).

All 26 checks pass. Build verified: pedal flag 0x50 on Cutoff (first
param), 5-param PRME (Cutoff/Res/Mode/Sweep/Rate), no stale "NOT notch"
text.

## Lessons

1. **Poles on the unit circle = infinite ringing.** Any resonant filter
   rewrite must be checked with a pole analysis (or the silence test) before
   shipping, not just with tone-sweep RMS values.
2. **Trapezoidal transform warps resonance.** Fine for gentle filters; for
   a high-Q "screaming" resonator it moves and flattens the peak. RBJ is
   exact at any Q.
3. **The user's A/B memory is the best regression signal.** "Decent before,
   awful now" immediately localised the regression to the 1.10 rewrite and
   told us which sound to restore.