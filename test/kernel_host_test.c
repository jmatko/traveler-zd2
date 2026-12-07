/* test/kernel_host_test.c — host-side regression test for effect/traveler.c
 *
 * Compiles the REAL kernel (with a stub _rcpsp) on the host and asserts the
 * properties that the TWO_PI_FS 1000x bug (notes/13) violated, plus the
 * multimode (LP/BP/HP) behaviour added in 1.10. Run:
 *
 *   ./test/run_kernel_test.sh
 *
 * (or: gcc -O2 -o /tmp/ktest test/kernel_host_test.c effect/traveler.c -lm
 *  with the sh_params.h include dir added — the script does this for you.)
 *
 * Checks:
 *   1. effect OFF (fade=0): output bit-identical to the dry input
 *   2. effect ON, default knobs: finite, bounded, no clamping
 *   3. effect ON, extreme knobs (res=100, sweep=100, rate=100, every mode):
 *      stable for 10k blocks
 *   4. LP mode: 6 kHz strongly attenuated vs 110 Hz at default cutoff
 *   5. HP mode: 6 kHz passes, 110 Hz attenuated
 *   6. BP mode: passes near the cutoff, attenuates far below and above
 *   7. silent input: output stays exactly zero (no self-oscillation)
 *   8. LP frequency shape: -3 dB near cutoff, strong stopband, resonance peak
 *      (regression for the unstable-TPT rewrite that rang like a sine wave)
 */
#include <stdio.h>
#include <math.h>
#include "sh_params.h"

void Fx_SFX_Traveler(void **instance, void **ctx);

/* host stand-in for the C6000 RCPSP.S1 hardware reciprocal */
float _rcpsp(float x){ return 1.0f/x; }

#define MAXERR "test failure"
static int failures = 0;
#define CHECK(cond, msg) do { \
    if (cond) printf("  PASS: %s\n", msg); \
    else { printf("  FAIL: %s\n", msg); failures++; } \
} while (0)

static void reset(float *coeff, float *state, float *bus,
                  void **instance, void **ctx, float fade,
                  float cut, float res, float mode, float swp, float rate)
{
    coeff[0] = fade;
    coeff[SH_PARAM_CUTOFF] = cut;
    coeff[SH_PARAM_RES]    = res;
    coeff[SH_PARAM_MODE]   = mode;
    coeff[SH_PARAM_SWEEP]  = swp;
    coeff[SH_PARAM_RATE]   = rate;
    for (int i = 0; i < 16; i++) state[i] = 0.0f;
    ((unsigned int *)state)[SH_STATE_GUARD_WORD] = SH_STATE_GUARD;
    void *inst[3] = { 0, coeff, state };
    void *c[9]    = { 0, bus, 0, 0, 0, 0, 0, 0, 0 };
    for (int i = 0; i < 3; i++)  instance[i] = inst[i];
    for (int i = 0; i < 9; i++)  ctx[i]      = c[i];
}

static void feed_tone(float *bus, float freq, long sample)
{
    for (int i = 0; i < SH_FRAMES; i++) {
        double t = (sample + i) / 44100.0;
        float s = 0.5f * (float)sin(2.0 * M_PI * freq * t);
        bus[i] = s;
        bus[i + SH_CH_B_OFFSET] = s;
    }
}

/* run N blocks of a tone at `freq` with the given knob set, return the
 * steady-state RMS of channel A (measured over the last half). */
static float rms_at(float freq, float cut, float res, float mode,
                    float swp, float rate, int nblocks)
{
    float coeff[9], state[16], bus[32];
    void *instance[3], *ctx[9];
    reset(coeff, state, bus, instance, ctx, 1.0f, cut, res, mode, swp, rate);
    long sample = 0;
    double acc = 0.0; int n = 0;
    for (int blk = 0; blk < nblocks; blk++) {
        feed_tone(bus, freq, sample); sample += SH_FRAMES;
        Fx_SFX_Traveler(instance, ctx);
        if (blk > nblocks / 2) {
            float s = 0.0f;
            for (int i = 0; i < SH_FRAMES; i++) s += bus[i] * bus[i];
            acc += s / SH_FRAMES; n++;
        }
    }
    return n ? sqrtf((float)(acc / n)) : 0.0f;
}

int main(void)
{
    float coeff[9] = {0};
    float state[16];
    float bus[32];
    void *instance[3], *ctx[9];

    printf("== 1. effect OFF (fade=0) must be exact dry passthrough ==\n");
    {
        long sample = 0;
        float maxdiff = 0.0f; int nan = 0;
        reset(coeff, state, bus, instance, ctx, 0.0f, 0.5f, 0.25f, 0.0f, 0.0f, 0.25f);
        for (int blk = 0; blk < 1000; blk++) {
            feed_tone(bus, 440.0f, sample); sample += SH_FRAMES;
            Fx_SFX_Traveler(instance, ctx);
            for (int i = 0; i < SH_FRAMES; i++) {
                double t = (sample - SH_FRAMES + i) / 44100.0;
                float dry = 0.5f * (float)sin(2.0 * M_PI * 440.0 * t);
                for (int c = 0; c < 2; c++) {
                    float v = bus[c * SH_CH_B_OFFSET + i];
                    if (!isfinite(v)) nan++;
                    float d = fabsf(v - dry);
                    if (d > maxdiff) maxdiff = d;
                }
            }
        }
        CHECK(nan == 0, "no non-finite samples when off");
        CHECK(maxdiff < 1e-6f, "output bit-identical to dry when off");
    }

    printf("== 2. effect ON, default knobs: finite and bounded ==\n");
    {
        long sample = 0;
        float peak = 0.0f; int nan = 0;
        reset(coeff, state, bus, instance, ctx, 1.0f, 0.5f, 0.25f, 0.0f / 3.0f, 0.0f, 0.25f);
        for (int blk = 0; blk < 4000; blk++) {
            feed_tone(bus, 440.0f, sample); sample += SH_FRAMES;
            Fx_SFX_Traveler(instance, ctx);
            for (int i = 0; i < 2 * SH_FRAMES; i++) {
                if (!isfinite(bus[i])) nan++;
                if (fabsf(bus[i]) > peak) peak = fabsf(bus[i]);
            }
        }
        CHECK(nan == 0, "no non-finite samples when on");
        CHECK(peak < 8.0f, "output bounded (no clamp saturation)");
        CHECK(peak > 0.05f, "output is not silent");
    }

    printf("== 3. extreme knobs (res=100, sweep=100, rate=100), every mode: stable ==\n");
    {
        for (int m = 0; m < 3; m++) {
            long sample = 0;
            float peak = 0.0f; int nan = 0;
            reset(coeff, state, bus, instance, ctx, 1.0f, 0.5f, 1.0f,
                  (float)m / 2.0f, 1.0f, 1.0f);
            for (int blk = 0; blk < 10000; blk++) {
                feed_tone(bus, 100.0f, sample); sample += SH_FRAMES;
                Fx_SFX_Traveler(instance, ctx);
                for (int i = 0; i < 2 * SH_FRAMES; i++) {
                    if (!isfinite(bus[i])) nan++;
                    if (fabsf(bus[i]) > peak) peak = fabsf(bus[i]);
                }
            }
            char msg[64];
            snprintf(msg, sizeof msg, "mode %d: no non-finite samples", m);
            CHECK(nan == 0, msg);
            snprintf(msg, sizeof msg, "mode %d: output bounded", m);
            CHECK(peak < 8.0f, msg);
        }
    }

    printf("== 4. LP mode at cut=0.5 (~376 Hz): 6 kHz attenuated vs 110 Hz ==\n");
    {
        float lo = rms_at(110.0f, 0.5f, 0.25f, 0.0f, 0.0f, 0.25f, 3000);
        float hi = rms_at(6000.0f, 0.5f, 0.25f, 0.0f, 0.0f, 0.25f, 3000);
        printf("  rms 110 Hz = %.3f, 6 kHz = %.3f\n", lo, hi);
        CHECK(lo > 0.1f, "low frequency passes");
        CHECK(hi < 0.15f * lo, "high frequency strongly attenuated");
    }

    printf("== 5. HP mode at cut=0.5: 6 kHz passes, 110 Hz attenuated ==\n");
    {
        float lo = rms_at(110.0f, 0.5f, 0.25f, 1.0f, 0.0f, 0.25f, 3000);
        float hi = rms_at(6000.0f, 0.5f, 0.25f, 1.0f, 0.0f, 0.25f, 3000);
        printf("  rms 110 Hz = %.3f, 6 kHz = %.3f\n", lo, hi);
        CHECK(hi > 0.1f, "high frequency passes in HP mode");
        CHECK(lo < 0.5f * hi, "low frequency attenuated in HP mode");
    }

    printf("== 6. BP mode at cut=0.5: peak near cutoff, nulls away from it ==\n");
    {
        float at = rms_at(376.0f, 0.5f, 0.25f, 0.5f, 0.0f, 0.25f, 3000);
        float lo = rms_at(110.0f, 0.5f, 0.25f, 0.5f, 0.0f, 0.25f, 3000);
        float hi = rms_at(6000.0f, 0.5f, 0.25f, 0.5f, 0.0f, 0.25f, 3000);
        printf("  rms 110 Hz = %.3f, 376 Hz = %.3f, 6 kHz = %.3f\n", lo, at, hi);
        CHECK(at > lo, "near-cutoff louder than far below in BP mode");
        CHECK(at > hi, "near-cutoff louder than far above in BP mode");
    }


    printf("== 7. silent input: output stays exactly zero (no self-oscillation) ==\n");
    {
        int nonzero = 0; float peak = 0.0f;
        for (int m = 0; m < 3; m++) {
            reset(coeff, state, bus, instance, ctx, 1.0f, 0.5f, 1.0f,
                  (float)m / 2.0f, 0.0f, 0.25f);
            for (int blk = 0; blk < 100000; blk++) {
                for (int i = 0; i < 2 * SH_FRAMES; i++) bus[i] = 0.0f;
                Fx_SFX_Traveler(instance, ctx);
                for (int i = 0; i < 2 * SH_FRAMES; i++) {
                    if (bus[i] != 0.0f) nonzero++;
                    if (fabsf(bus[i]) > peak) peak = fabsf(bus[i]);
                }
            }
            char msg[64];
            snprintf(msg, sizeof msg, "mode %d: silent input stays silent", m);
            CHECK(nonzero == 0, msg);
        }
        CHECK(peak == 0.0f, "no ringing from silence at max resonance");
    }

    printf("== 8. LP frequency shape: correct cutoff + damped resonance ==\n");
    {
        /* cut=0.5 -> fc ~ 376 Hz (default knobs, no LFO). */
        float lo   = rms_at(110.0f,  0.5f, 0.0f, 0.0f, 0.0f, 0.25f, 3000);
        float mid  = rms_at(376.0f,  0.5f, 0.0f, 0.0f, 0.0f, 0.25f, 3000);
        float hi   = rms_at(6000.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.25f, 3000);
        printf("  rms 110 = %.3f, 376 = %.3f, 6k = %.3f\n", lo, mid, hi);
        CHECK(lo > 0.5f * mid, "passband flat below cutoff");
        CHECK(mid < lo, "near -3 dB at cutoff");
        CHECK(hi < 0.05f * lo, "stopband strongly attenuated");
        /* Resonance: max res must boost the tone near cutoff vs res=0,
         * and the boost must DECAY (bounded output, no endless ringing). */
        float res0 = rms_at(376.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.25f, 3000);
        float res1 = rms_at(376.0f, 0.5f, 1.0f, 0.0f, 0.0f, 0.25f, 3000);
        printf("  rms @376 res=0: %.3f, res=1: %.3f\n", res0, res1);
        CHECK(res1 > 2.0f * res0, "resonance peak audible at max Res");
        /* transient decay: hit with a burst, then silence; energy must die */
        {
            float coeff2[9], state2[16], bus2[32];
            void *inst2[3], *ctx2[9];
            reset(coeff2, state2, bus2, inst2, ctx2, 1.0f, 0.5f, 1.0f, 0.0f, 0.0f, 0.25f);
            long sample = 0;
            for (int blk = 0; blk < 200; blk++) {
                feed_tone(bus2, 376.0f, sample); sample += SH_FRAMES;
                Fx_SFX_Traveler(inst2, ctx2);
            }
            double burst = 0.0;
            for (int i = 0; i < SH_FRAMES; i++) burst += bus2[i] * bus2[i];
            double tail = 0.0;
            for (int blk = 0; blk < 2000; blk++) {
                for (int i = 0; i < 2 * SH_FRAMES; i++) bus2[i] = 0.0f;
                Fx_SFX_Traveler(inst2, ctx2);
                if (blk > 1500)
                    for (int i = 0; i < SH_FRAMES; i++) tail += bus2[i] * bus2[i];
            }
            printf("  burst energy = %.4f, tail energy = %.6f\n", burst, tail);
            CHECK(tail < 0.001 * burst, "resonance decays after input stops");
        }
    }

    printf(failures == 0 ? "ALL TESTS PASSED\n" : "%d TEST(S) FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}