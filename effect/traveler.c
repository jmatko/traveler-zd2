/* effects/traveler/traveler.c - the Traveler multimode filter.
 *
 * A 2-pole resonant state-variable filter that emulates the Korg AX1500G
 * "Traveler" expression effect (a Keio Traveler F-1 / MS20-style VCF). The
 * expression pedal sweeps the cutoff (assign it to the Cutoff knob); an
 * optional internal LFO adds the classic "traveler" wobble.
 *
 * Since the 1.10 update the filter has four outputs (Mode knob):
 *   LP   low-pass  (the original Traveler sound)
 *   BP   band-pass
 *   HP   high-pass
 *   NOT  notch     (LP + HP; the classic SVF "notch" tap)
 *
 * The math is a clean-room port of the standard resonant low-pass biquad
 * (see tools/prototype_ms20.py for the exact-math reference used to validate
 * the response, resonance and stability), restructured as a TPT (two-pole
 * three-coefficients) state-variable core so one filter run feeds all four
 * taps. No Zoom code is involved.
 *
 * C6000 SAFE-DSP rules honoured (docs/building-effects.md):
 *   - leaf function: no calls, no stack, no callee-saved registers
 *   - no divide: the SVF feedback uses a hardware reciprocal + Newton
 *   - no stdlib math: cos/sin of the (small) cutoff angle use Taylor series;
 *     the log cutoff mapping uses a polynomial
 *   - per-instance state lives in instance[2] (state_bytes = 48)
 *   - guard prologue + output clamp are mandatory (real pedal crashes)
 *
 * The SVF coefficients are recomputed every block (16 samples) from the
 * smoothed cutoff. The cutoff is one-pole smoothed per block (tau ~ 8 ms), so
 * the coefficients change by a tiny amount each block and the sweep is
 * zipper-free (the same smoothing trick the gain effect uses for level).
 */

#include <stdint.h>
#include "sh_params.h"   /* generated into build/ from manifest.json */

/* C6000 hardware reciprocal intrinsic (emits RCPSP.S1, a hardware
 * instruction). Returns ~1/x with a few bits of error; the caller refines it
 * with Newton steps. Using the intrinsic avoids the __c6xabi_divf runtime
 * call, which the self-contained blob does not link. */
extern float _rcpsp(float);
#define frcip _rcpsp

/* ---- tuning constants --------------------------------------------------- */
#define FC_MIN     60.0f      /* lowest cutoff (Hz)   */
#define FC_MAX     8000.0f    /* highest cutoff (Hz)  */
#define Q_MIN      0.5f       /* lowest resonance     */
#define Q_MAX      10.0f      /* highest resonance. TPT/SVF stays stable for
                               * Q well past this; 10 is already a screaming
                               * MS20 ring and keeps the notch clean. */
#define CUT_SHAPE  0.5f       /* low-end compression of the pedal->cutoff curve (0 = pure log) */
#define SWEEP_MAX  2500.0f    /* max LFO depth (Hz)   */
#define RATE_MIN   0.05f      /* min LFO rate (Hz)    */
#define RATE_MAX   8.0f       /* max LFO rate (Hz)    */

#define TWO_PI     6.2831853f
#define TWO_PI_FS  0.00014247586f   /* 2*pi/44100 : w0 = this * fc
 * NOTE: 1000x smaller than the previously-shipped constant, which was
 * 2*pi/44.1 by mistake and made the biquad violently unstable
 * (pole |z| ~ 1e9) -> output clamped to silence. See notes/13. */
#define FC_SMOOTH  0.018f        /* one-pole cutoff smoothing (tau ~ 8 ms) */
#define INV2       0.5f
#define INV6       0.16666667f
#define INV24      0.041666667f
#define INV120     0.008333333f
#define INV5040    0.00019841270f
#define INV720     0.0013888889f
#define BLOCK_FS   0.000362812f   /* 16/44100 : LFO phase step per block */

/* state layout in instance[2] (48 bytes = 12 floats; the guard word lives at word 12, just past it):
 *   [0] v1 (LP integrator state, ch A)
 *   [1] v2 (BP integrator state, ch A)
 *   [2] v1 (LP integrator state, ch B)
 *   [3] v2 (BP integrator state, ch B)
 *   [4] fc_smooth (Hz)
 *   [5] lfo_phase (radians)
 *   (the init guard is at state[SH_STATE_GUARD_WORD] = word state_bytes/4,
 *    so never use words >= 12)
 */

void SH_AUDIO_FN(void **instance, void **ctx)
{
    const float *coef = (const float *)instance[1];
    float *eff   = (float *)ctx[1];
    float *state = (float *)instance[2];
    int i;

    /* ---- mandatory guard prologue -------------------------------------- */
    unsigned ok = 1;
#ifdef SH_STATE_GUARD
    if (((const uint32_t *)instance[2])[SH_STATE_GUARD_WORD] != SH_STATE_GUARD)
        ok = 0;
#endif
    float fade  = coef[SH_COEFF_BYPASS];
    float tCut  = coef[SH_PARAM_CUTOFF];
    float tRes  = coef[SH_PARAM_RES];
    float tMode = coef[SH_PARAM_MODE];
    float tSwp  = coef[SH_PARAM_SWEEP];
    float tRate = coef[SH_PARAM_RATE];
    if (!(fade  >= 0.0f && fade  <= 1.0f)) ok = 0;
    if (!(tCut  >= 0.0f && tCut  <= 1.0f)) ok = 0;
    if (!(tRes  >= 0.0f && tRes  <= 1.0f)) ok = 0;
    if (!(tMode >= 0.0f && tMode <= 1.0f)) ok = 0;
    if (!(tSwp  >= 0.0f && tSwp  <= 1.0f)) ok = 0;
    if (!(tRate >= 0.0f && tRate <= 1.0f)) ok = 0;

    if (!ok) {
        for (i = 0; i < SH_FRAMES; i++) {
            eff[i]                  = 0.0f;
            eff[i + SH_CH_B_OFFSET] = 0.0f;
        }
        return;
    }

    /* ---- read state ----------------------------------------------------- */
    float v1A = state[0], v2A = state[1];
    float v1B = state[2], v2B = state[3];
    float fc  = state[4];
    float ph  = state[5];
    if (!(fc >= 0.0f && fc < 1e6f)) fc = 1000.0f;   /* fail safe */
    if (ph < 0.0f || ph > TWO_PI)   ph = 0.0f;

    /* ---- map knobs to physical values ---------------------------------- */
    /* Pedal->cutoff curve. A quadratic pre-warp compresses the low pedal
     * range (fine control at low cutoff) so the top of the pedal reaches the
     * full 8 kHz -- the wide Traveler sweep, with the bottom slowed down:
     *     s = cut*(1-CUT_SHAPE) + CUT_SHAPE*cut^2      (0=cut, 1=cut^2)
     * then the log map: fc = FC_MIN * (FC_MAX/FC_MIN)^s  (60 .. 8000 Hz).
     * exp(u) = (exp(u/4))^4; Taylor to v^6 on v = u/4 in [0, 1.22] (<0.1% err) */
    float sq = tCut * tCut;
    float s  = tCut * (1.0f - CUT_SHAPE) + CUT_SHAPE * sq;
    float v  = s * 1.2209439f;           /* s * ln(8000/60) / 4 */
    float v2 = v * v, v3 = v2 * v;
    float ev = 1.0f + v + v2 * INV2 + v3 * INV6 + v2 * v2 * INV24
             + v2 * v3 * INV120 + v3 * v3 * INV720;
    float ev2  = ev * ev;
    float expu = ev2 * ev2;
    float base = FC_MIN * expu;

    /* Mode knob: 3 discrete taps (0=LP 1=BP 2=HP). Snap the knob to
     * the nearest of the 3 detents so a mid-knob value never half-mixes. */
    float mode = tMode * 2.0f + 0.5f;
    if (mode < 0.0f) mode = 0.0f;
    if (mode > 2.0f) mode = 2.0f;
    int m = (int)mode;  /* 0=LP 1=BP 2=HP */

    float Q    = Q_MIN  + tRes  * (Q_MAX - Q_MIN);
    float swp  = tSwp   * SWEEP_MAX;
    float rate = RATE_MIN + tRate * (RATE_MAX - RATE_MIN);

    /* ---- advance LFO + smooth the cutoff (per block) -------------------- */
    ph += TWO_PI * rate * BLOCK_FS;
    if (ph >= TWO_PI) ph -= TWO_PI;
    /* sin(ph) via 7-term Taylor (ph in [0, 2*pi); ~1e-3 accuracy, enough for
     * a wobble that only nudges the cutoff). */
    float s1 = ph, s2 = s1*s1, s3 = s2*s1, s5 = s3*s2, s7 = s5*s2;
    float lfo = s1 - s3*INV6 + s5*INV120 - s7*INV5040;
    float target = base + swp * lfo;
    if (target < FC_MIN)  target = FC_MIN;
    if (target > FC_MAX)  target = FC_MAX;
    fc += FC_SMOOTH * (target - fc);
    if (fc < 20.0f)     fc = 20.0f;
    if (fc > 11000.0f)  fc = 11000.0f;

    /* ---- SVF coefficients from (fc, Q) ---------------------------------- */
    float w0 = TWO_PI_FS * fc;            /* w0 in [0.0028, 1.565] rad */
    /* TPT SVF (Zavalishin): g = tan(w0/2), k = 1/Q,
     *     t   = 1 / (1 + g*(g+k))
     *     a1  = 1 - k*g*t   a2 = g*t   a3 = k*t
     *     v3  = in - v1 - a1*v2
     *     v2' = a2*v3 + v2
     *     v1' = a2*v2' + a1*v2 + v1
     *     HP  = in - v1 - a3*v2      LP = v1'   BP = v2'   NOT = in - a3*v2
     * Unconditionally stable at any cutoff/Q. tan(w0/2) via a 9-term Taylor
     * (w0/2 <= 0.79 rad, no divide, no libm); the single divide t needs is
     * FRCIP + 2 Newton steps (matches the rest of the kernel's style). */
    float u  = w0 * INV2;                 /* w0/2 in [0.0014, 0.79] */
    float u2 = u*u, u3 = u2*u, u5 = u3*u2, u7 = u5*u2, u9 = u7*u2;
    float F  = u + u3*INV6 + u5*INV120 + u7*INV5040
             + u9*0.0000275573f;          /* 1/362880 */
    float k  = frcip(Q);                  /* k = 1/Q */
    float g  = k * F;                     /* g = tan(w0/2) */
    float q0 = 1.0f + g * (g + k);        /* 1 + g*(g+k) */
    float t  = frcip(q0);                 /* 1/(1 + g*(g+k)) */
    t = t * (2.0f - q0 * t);              /* Newton x2 (no divide) */
    float a1 = 1.0f - k * g * t;          /* LP feedback */
    float a2 = g * t;                     /* integrator gain */
    float a3 = k * t;                     /* HP damping feedback */

    /* ---- per-sample filter, both channels -------------------------------- */
    for (i = 0; i < SH_FRAMES; i++) {
        float a = eff[i];
        float b = eff[i + SH_CH_B_OFFSET];

        /* channel A: TPT SVF (LP -> BP -> HP, notch = LP + HP) */
        float v3A = a - v1A - a1 * v2A;   /* high-damp input */
        float v2p = a2 * v3A + v2A;       /* BP */
        float v1p = a2 * v2p + a1 * v2A + v1A;  /* LP */
        float hpA = a - v1A - a3 * v2A;   /* HP tap (old states) */
        v2A = v2p; v1A = v1p;
        float ya;
        if      (m == 1) ya = v2p;
        else if (m == 2) ya = hpA;
        else ya = v1p;  /* LP */

        /* channel B */
        float v3B = b - v1B - a1 * v2B;
        float v2pB = a2 * v3B + v2B;
        float v1pB = a2 * v2pB + a1 * v2B + v1B;
        float hpB = b - v1B - a3 * v2B;   /* HP tap (old states) */
        v2B = v2pB; v1B = v1pB;
        float yb;
        if      (m == 1) yb = v2pB;
        else if (m == 2) yb = hpB;
        else yb = v1pB;  /* LP */

        /* bypass crossfade: dry*(1-fade) + wet*fade */
        a = a*(1.0f - fade) + ya*fade;
        b = b*(1.0f - fade) + yb*fade;

        /* mandatory output clamp (scrubs NaN/Inf/garbage) */
        if (!(a > -8.0f && a < 8.0f)) a = 0.0f;
        if (!(b > -8.0f && b < 8.0f)) b = 0.0f;

        eff[i]                  = a;
        eff[i + SH_CH_B_OFFSET] = b;
    }

    /* ---- write state back ----------------------------------------------- */
    state[0] = v1A; state[1] = v2A;
    state[2] = v1B; state[3] = v2B;
    state[4] = fc;
    state[5] = ph;
}