/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Grigorii Bezborodov */
/* Host test of KRIECHSTROM's eight effects of the FX layer (firmware/src/krst_punch.c through perform.c), on the whole
 * firmware's mix (hostsim.c: a bass line, a chord, a drum part at 120 BPM), measured at the output, against the same
 * song without them. Each render runs in a child process: the song from the same start, bit for bit.
 *   - each held two bars from bar 3, let go, then two more bars; the change against the dry render (RMS of the
 *     difference / RMS of the dry) in its first 1/16 and in its last two beats:
 *     PRESS and SHORTWAVE in at once (the first beat already most of the way), the slow ones soft (the first 1/16 well
 *     under the last beats) and growing;
 *   - none louder than the mix (the RMS while held at most 1.15 of the dry's), no clicks (the largest step a sample
 *     at most 1.6 of the dry's; CORRODE's held samples and crackle excepted), no more energy above 6 kHz than the dry
 *     has, by much (CORRODE excepted);
 *   - let go: the dry back (BUILD at once: within 23 ms; the others within half a second), TUNNEL's tail ringing out
 *     in the song's delay and reverb after it;
 *   - SHREDDER mono while it shreds and nothing at 58 BPM; BLACKOUT near silence at its end and back after 250 ms.
 * krst_punch_test [DEMO_DIR]: each as a WAV (a bar dry, two held, a bar after) for listening. */
#define main hostsim_main
#include "hostsim.c"
#undef main
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

static int check(const char *what, int ok)
{
    printf("krst punch: %-78s %s\n", what, ok ? "ok" : "FAIL");
    return ok ? 0 : 1;
}

#define BEAT 22050u
#define BAR (4u * BEAT)
#define T0 (2u * BAR)                              /* pressed (on a beat) */
#define REL (T0 + 2u * BAR)                        /* let go */
#define FR (REL + 2u * BAR)
static int32_t *buf;                               /* shared: [render][L R ...] */
static uint32_t r_bpm;

static void song_setup(uint32_t bpm)
{
    static const uint8_t ACID[16] = {45, 45, 57, 45, 0, 48, 45, 55, 45, 0, 57, 52, 45, 48, 0, 50};
    static const uint8_t AM[4] = {57, 60, 64, 67};
    track_t *t1 = &trk[0], *t2 = &trk[1], *td = &trk[3];
    uint32_t i;
    memset(trk, 0, sizeof trk);
    host_tracks_init();
    memcpy((void *)perf_map, PF_DEF, sizeof PF_DEF);
    song.g[G_BPM] = (int16_t)bpm;
    song.g[G_DMIX] = 50;                           /* (the delay heard: TUNNEL throws into it) */
    host_preset(t1, 0, 4);
    host_preset(t2, 1, 5);
    host_drums(td);
    for (i = 0; i < 16u; i++) {
        uint8_t n = ACID[i], d[4], k = 0;
        put_step(t1, i, n ? 1u : 0u, &n, n ? ST_NOTE : ST_REST, 0);
        put_step(t2, i, i % 8u == 0u ? 4u : 0u, AM, i % 8u == 0u ? ST_NOTE : ST_TIE, 0);
        if (i % 4u == 0u) d[k++] = 36;
        if (i % 2u == 0u) d[k++] = 42;
        if (i == 4u || i == 12u) d[k++] = 38;
        put_step(td, i, k, d, k ? ST_NOTE : ST_REST, 0);
    }
    trk[0].p[P_PAN] = -40;
    trk[1].p[P_PAN] = 40;
    for (i = 0; i < NTRK; i++)                     /* (the mix under the master's limiter: what the effects do is */
        trk[i].p[P_LEVEL] = (int16_t)(trk[i].p[P_LEVEL] * 85 / 100);   /* theirs, not the limiter's) */
}
/* one render into buf slot s: effect e (PF_N none) held from T0 to REL */
static void render(uint32_t s, uint32_t e, uint32_t bpm)
{
    pid_t pid = fork();
    if (pid == 0) {
        int32_t o[2 * CTL], *b = buf + (size_t)s * 2u * FR;
        uint32_t t, i;
        song_setup(bpm);
        transport_req = 1;
        for (t = 0; t < FR; t += CTL) {
            if (e != PF_N && t <= T0 && T0 < t + CTL)
                perf_press(e, 1);
            if (e != PF_N && t <= REL && REL < t + CTL)
                perf_press(e, 0);
            mix_block(o, CTL);
            for (i = 0; i < CTL && t + i < FR; i++) {
                b[2u * (t + i)] = o[2 * i];
                b[2u * (t + i) + 1u] = o[2 * i + 1];
            }
        }
        _exit(0);
    }
    waitpid(pid, 0, 0);
}
static const int32_t *R(uint32_t s) { return buf + (size_t)s * 2u * FR; }
static double rms(const int32_t *x, uint32_t a, uint32_t b)
{
    double e = 0;
    uint32_t t;
    for (t = a; t < b; t++)
        e += (double)x[2u * t] * x[2u * t] + (double)x[2u * t + 1u] * x[2u * t + 1u];
    return sqrt(e / (2.0 * (b - a)) + 1e-9);
}
static double diff(const int32_t *w, const int32_t *d, uint32_t a, uint32_t b)   /* RMS(w - d) / RMS(d) */
{
    double e = 0;
    uint32_t t;
    for (t = 2u * a; t < 2u * b; t++)
        e += ((double)w[t] - d[t]) * ((double)w[t] - d[t]);
    return sqrt(e / (2.0 * (b - a))) / rms(d, a, b);
}
static int32_t max_step(const int32_t *x, uint32_t a, uint32_t b)
{
    int32_t m = 0;
    uint32_t t, c;
    for (c = 0; c < 2u; c++)
        for (t = a + 1u; t < b; t++) {
            int32_t s = abs(x[2u * t + c] - x[2u * (t - 1u) + c]);
            m = s > m ? s : m;
        }
    return m;
}
static double hf_share(const int32_t *x, uint32_t a, uint32_t b)   /* energy above ~6 kHz (a 4-pole high-pass) / all */
{
    double y[4] = {0}, px[4] = {0}, e = 0, all = 0, k = exp(-2 * M_PI * 6000.0 / FS);
    uint32_t t, j;
    for (t = a; t < b; t++) {
        double v = (x[2u * t] + x[2u * t + 1u]) * 0.5, u = v;
        for (j = 0; j < 4u; j++) {                 /* one-pole high-passes */
            double o = k * (y[j] + u - px[j]);
            px[j] = u;
            y[j] = o;
            u = o;
        }
        if (t > a + 2000u)
            e += u * u, all += v * v;
    }
    return e / (all + 1e-9);
}
/* the cuts: where the output's 3 ms level falls below half the dry's (PISTON) */
static uint32_t chops(const int32_t *w, const int32_t *d, uint32_t a, uint32_t b)
{
    uint32_t t, n = 0;
    int low = 0;
    for (t = a; t + 128u < b; t += 32u) {
        double rw = rms(w, t, t + 128u), rd = rms(d, t, t + 128u);
        int l = rd > 50.0 && rw < 0.5 * rd;
        n += l && !low;
        low = l;
    }
    return n;
}
static void wav_out(const char *dir, const char *name, uint32_t s)
{
    char path[512];
    FILE *f;
    uint32_t t;
    snprintf(path, sizeof path, "%s/%s.wav", dir, name);
    if (!(f = fopen(path, "wb")))
        return;
    wav_hdr(f, FR - BAR);
    for (t = BAR; t < FR; t++)
        wav_put(f, R(s)[2u * t], R(s)[2u * t + 1u]);
    fclose(f);
}

int main(int argc, char **argv)
{
    static const char *const NAME[8] = {"PRESS", "PISTON", "BUILD", "TUNNEL", "SHREDDER", "BLACKOUT", "SHORTWAVE", "CORRODE"};
    int bad = 0, k;
    char what[200];
    size_t sz = (size_t)11u * 2u * FR * sizeof(int32_t);
    buf = mmap(0, sz, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    if (buf == MAP_FAILED)
        return 1;
    r_bpm = 120;
    render(0, PF_N, 120);
    {   /* the song twice: the same, bit for bit (the comparison's ground) */
        render(9, PF_N, 120);
        bad += check("the dry song twice: bit for bit", !memcmp(R(0), R(9), 2u * FR * sizeof(int32_t)));
    }
    {
        uint32_t t;
        int32_t pk = 0;
        for (t = 0; t < 2u * FR; t++)
            pk = abs(R(0)[t]) > pk ? abs(R(0)[t]) : pk;
        snprintf(what, sizeof what, "the dry song under the limiter (peak %d, RMS %.0f)", pk, rms(R(0), BAR, FR));
        bad += check(what, pk < 26000);
    }
    for (k = 0; k < 8; k++)
        render(1u + (uint32_t)k, PF_PRESS + (uint32_t)k, 120);
    for (k = 0; k < 8; k++) {
        const int32_t *w = R(1u + (uint32_t)k), *d = R(0);
        uint32_t e = PF_PRESS + (uint32_t)k;
        double first = diff(w, d, T0, T0 + BEAT / 4u), beat1 = diff(w, d, T0 + BEAT, T0 + 2u * BEAT);
        double last = diff(w, d, T0 + 6u * BEAT, REL), lv = rms(w, T0, REL) / rms(d, T0, REL);
        int32_t st = max_step(w, T0 - 2000u, REL + BEAT), sd = max_step(d, T0 - 2000u, REL + BEAT);
        double hw = hf_share(w, T0, REL), hd = hf_share(d, T0, REL);
        int fast = e == PF_PRESS || e == PF_SWAV || e == PF_SHRD;   /* (SHREDDER: its 1/16 repeated at once) */
        snprintf(what, sizeof what, "%s: %s (first 1/16 %.2f, beat 2 %.2f, last beats %.2f)", NAME[k],
                 fast ? "in at once" : "in softly, growing", first, beat1, last);
        if (e == PF_PISTN) {                       /* (PISTON chops from the start: it grows in speed) */
            uint32_t a0 = chops(w, d, T0, T0 + 2u * BEAT), a1 = chops(w, d, REL - 2u * BEAT, REL);
            snprintf(what, sizeof what, "PISTON: chops, faster as it is held (%u cuts in its first two beats, %u in its last)", a0, a1);
            bad += check(what, a0 >= 2u && a0 <= 4u && a1 >= 4u * a0);
        } else if (e == PF_BLKO) {                 /* (BLACKOUT: its level falls; it starts 3.6 ms late) */
            double l1 = rms(w, T0, T0 + BEAT) / rms(d, T0, T0 + BEAT), l2 = rms(w, T0 + 4u * BEAT, T0 + 5u * BEAT) / rms(d, T0 + 4u * BEAT, T0 + 5u * BEAT);
            snprintf(what, sizeof what, "BLACKOUT: the power falls (level %.2f in its first beat, %.2f halfway)", l1, l2);
            bad += check(what, l1 > 0.7 && l2 < 0.6 * l1);
        } else
            bad += check(what, last > 0.2 && (fast ? beat1 > 0.6 * last : first < 0.5 * last && beat1 < 0.8 * last));
        snprintf(what, sizeof what, "%s: no louder than the mix (RMS %.2f of the dry's%s)", NAME[k], lv,
                 e == PF_CORR ? ", CORRODE under it: its edges sound louder" : "");
        bad += check(what, lv <= (e == PF_CORR ? 0.8 : 1.15));
        if (e != PF_CORR) {
            snprintf(what, sizeof what, "%s: no clicks (largest step %d, dry %d), above 6 kHz %.4f (dry %.4f)", NAME[k],
                     st, sd, hw, hd);
            bad += check(what, st <= sd * 16 / 10 && hw <= hd * 1.5 + 0.0005);
        }
        if (e == PF_BUILD) {
            double back = diff(w, d, REL + 1024u, REL + BEAT);
            snprintf(what, sizeof what, "BUILD: let go, the whole mix at once (diff %.3f from 23 ms on)", back);
            bad += check(what, back < 0.05);
        } else if (e == PF_TUNL) {
            double t1 = diff(w, d, REL + BEAT / 2u, REL + BEAT + BEAT / 2u), t2 = diff(w, d, REL + 6u * BEAT, FR);
            snprintf(what, sizeof what, "TUNNEL: let go, its tail rings out (diff %.2f in the first beat, %.3f later)", t1, t2);
            bad += check(what, t1 > 0.05 && t2 < t1);
        } else {
            uint32_t at = e == PF_BLKO ? REL + BEAT : REL + BEAT / 2u;
            double back = diff(w, d, at, at + BEAT);
            snprintf(what, sizeof what, "%s: let go, the dry back (diff %.3f)", NAME[k], back);
            bad += check(what, back < 0.05);
        }
        if (e == PF_SHRD) {
            uint32_t t;
            int32_t m = 0;
            for (t = T0 + BEAT; t < REL; t++)
                m = abs(w[2u * t] - w[2u * t + 1u]) > m ? abs(w[2u * t] - w[2u * t + 1u]) : m;
            snprintf(what, sizeof what, "SHREDDER: mono while it shreds (|L - R| at most %d)", m);
            bad += check(what, m <= 16);
        }
        if (e == PF_BLKO) {
            double end = rms(w, REL - BEAT / 2u, REL) / rms(d, REL - BEAT / 2u, REL);
            snprintf(what, sizeof what, "BLACKOUT: the power gone at its end (RMS %.3f of the dry's)", end);
            bad += check(what, end < 0.15);
        }
    }
    render(10, PF_N, 58);
    render(9, PF_SHRD, 58);
    bad += check("SHREDDER at 58 BPM: nothing (too slow for the line), bit for bit",
                 !memcmp(R(9), R(10), 2u * FR * sizeof(int32_t)));
    if (argc > 1)
        for (k = 0; k < 8; k++)
            wav_out(argv[1], NAME[k], 1u + (uint32_t)k);
    if (argc > 1)
        wav_out(argv[1], "dry", 0);
    printf(bad ? "KRST PUNCH TEST FAILED\n" : "krst punch: all ok\n");
    return bad ? 1 : 0;
}
