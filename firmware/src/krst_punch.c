/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Grigorii Bezborodov */
/* KRIECHSTROM: eight effects of its own in the FX hold layer (perform.c includes this file), first made for
 * KRIECHSTROM for VIBE FM. Each comes in at its own pace (PN_GROW, in beats: PRESS and SHORTWAVE at once, the
 * builds over two bars) and lets go in a 1/16 (BUILD at once: the drop).
 *   PRESS      the mix pumped on every quarter, as EBM's sidechain; in at once
 *   PISTON     the mix chopped, faster as it is held: 1/4, 1/8, 1/16, 1/32
 *   BUILD      a high-pass rising from 30 Hz to about 3 kHz over two bars; let go, the whole mix at once
 *   TUNNEL     the mix darker and further away, into the song's DLY and REVERB (their feedback raised); let go, it
 *              comes back and the buses ring out (perf_tunnel, before the buses)
 *   SHREDDER   the 1/16s: first the one it started on repeated, then the last beat's shuffled in pairs, then at random
 *              and some backwards. Mono, from the loop's buffer (sl_buf as one 22.05 kHz line of 743 ms): it shuffles
 *              the last four 1/16s from 101 BPM, fewer below, and does nothing under 61 BPM. A buffer effect: with
 *              REPEAT, REVERSE, TAPE STOP, FREEZE, OCT UP / DN the last pressed plays
 *   BLACKOUT   the power failing over two bars: the mix pitched down slower and slower (the OCT shifter's two taps at
 *              a falling speed), darker, quieter, a 50 Hz hum, then nothing; let go, it comes back over 250 ms.
 *              A buffer effect
 *   SHORTWAVE  a narrow band, mono, its tuning slowly off, a soft steady static; in quickly
 *   CORRODE    the rate and the bits falling the longer it is held, a low-pass, crackle growing
 * Idle (none held, none fading) nothing runs: the output is as before, bit for bit. */

/* beats to all of it, x16 (PRESS 0.19, SHORTWAVE 0.5, TUNNEL 4, the rest 8) */
static const uint16_t PN_GROW[PN_N] = {3, 128, 128, 64, 128, 128, 8, 128};

static struct {
    int32_t lv[PN_N];                  /* each one's level now, Q15 (in over 20 ms, out over a 1/16) */
    int32_t d[PN_N];                   /* how far each has grown, Q15 (eased) */
    uint32_t ht[PN_N];                 /* samples held */
    uint32_t on;                       /* the ones at work this block (bits from PF_PRESS) */
    int32_t pg;                        /* PISTON: its gate, Q15 */
    int32_t b1[2], b2[2];              /* BUILD: its two one-poles, x256 */
    int32_t bc;                        /* .. their coefficient this block, Q15 */
    int32_t tl[2];                     /* TUNNEL: its low-pass, x1 */
    int32_t sh[2], so[2];              /* SHORTWAVE: high-pass x256, two low-pass poles */
    uint32_t sph, srn;                 /* .. its tuning's phase, the static's noise */
    int32_t ch[2], cl[2], cc;          /* CORRODE: the held sample, its low-pass, the counter (Q8) */
    int32_t cdiv, cq8, cstep, ccrk, cg; /* .. this block's hold (Q8), levels (Q8), step, crackle's chance, level (Q15) */
    /* SHREDDER */
    uint32_t xs16, xsrc, xoff, xpool;  /* the 1/16 now (count since it began), its source (samples), place in it, the
                                        * 1/16s the line holds behind the one written */
    uint32_t xrec;                     /* 1/16s written since it went on writing (after the first one's repeats) */
    uint8_t xrev, xgo;                 /* the 1/16 backwards; writing again */
    /* BLACKOUT */
    int32_t pow;                       /* the power, Q15 (32768 on) */
    int32_t bl[2];                     /* its low-pass */
    uint32_t hum;                      /* the hum's phase */
    int32_t hamp;                      /* .. its level this block, Q15 */
    uint32_t bw, binc;                 /* .. its taps' window (samples) and their step a sample, this block */
} pn = {.pg = 32768, .pow = 32768};

static int32_t pn_ease(int32_t x)                    /* smoothstep, Q15 */
{
    int32_t x2;
    x = clamp(x, 0, 32768);
    x2 = (x * x) >> 15;
    return (x2 * (98304 - 2 * x)) >> 15;
}
static uint32_t pn_rnd(void)
{
    uint32_t s = pn.srn ? pn.srn : 0x2611BEEFu;
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return pn.srn = s;
}
static int32_t pn_isqrt(int32_t v)                   /* sqrt of a Q15, Q15 */
{
    uint32_t x = (uint32_t)v << 15, r = 0, b = 1u << 30;
    while (b > x)
        b >>= 2;
    while (b) {
        if (x >= r + b) {
            x -= r + b;
            r = (r >> 1) + b;
        } else
            r >>= 1;
        b >>= 2;
    }
    return (int32_t)r;
}

/* each block, from perf_begin: the levels, how far each has grown, the per-block coefficients */
static __attribute__((noinline)) void pn_begin(uint32_t act, uint32_t n)
{
    uint32_t k, beat = beat_samples(), up = n * 37u, down = (n << 17) / (beat ? beat : 1u) + 1u;
    pn.on = 0;
    for (k = 0; k < PN_N; k++) {
        uint32_t held = (act >> (PF_PRESS + k)) & 1u, gs = (PN_GROW[k] * (beat >> 4)) >> 6;
        int32_t x;
        pn.lv[k] = held ? clamp(pn.lv[k] + (int32_t)up, 0, 32768) :
                          clamp(pn.lv[k] - (k == PF_BUILD - PF_PRESS ? 32768 : (int32_t)down), 0, 32768);
        pn.ht[k] = held ? (pn.ht[k] < 0x3FFFFFFu ? pn.ht[k] + n : pn.ht[k]) : 0u;
        gs = gs ? gs : 1u;
        x = (int32_t)(((pn.ht[k] >> 6 < gs ? pn.ht[k] >> 6 : gs) << 15) / gs);   /* (held / its time, Q15) */
        x = PN_GROW[k] < 16u ? x : 3932 + ((x * 28836) >> 15);     /* (the slow ones start at 0.12) */
        pn.d[k] = pn_ease(x);
        if (pn.lv[k])
            pn.on |= 1u << k;
    }
    if (pn.on & (1u << (PF_BUILD - PF_PRESS))) {     /* BUILD: 30 Hz * 2^(6.6 d), as a one-pole's coefficient */
        int32_t e = (pn.d[PF_BUILD - PF_PRESS] * 27034) >> 15, i = e >> 12, f = e & 4095;
        int32_t p = 4096 + ((f * (2689 + ((1407 * f) >> 12))) >> 12);
        pn.bc = clamp(((140 * p) >> 12) << i, 1, 29491);
    }
    if (pn.on & (1u << (PF_CORR - PF_PRESS))) {      /* CORRODE: the hold and the levels by the time held */
        int32_t hs = clamp((int32_t)(((pn.ht[PF_CORR - PF_PRESS] >> 4) << 8) / 2756u), 0, 30 * 256);   /* (seconds, Q8) */
        int32_t q8 = (96 << 16) / (256 + ((hs * 640) >> 8));        /* 96 / (1 + 2.5 s), Q8 */
        pn.cdiv = clamp(256 + ((((hs * hs) >> 8) * 4)), 256, 40 * 256);
        pn.cq8 = q8 < 3 * 256 ? 3 * 256 : q8;
        pn.cstep = (32768 << 8) / pn.cq8;
        pn.ccrk = 1288 + ((1288 * 3 * hs) >> 8);                    /* (0.0003 (1 + 3 s), of 2^22) */
        pn.cg = clamp(23000 - ((hs * 660) >> 8), 16400, 23000);       /* (-3 dB, to -6 dB at 10 s: its edges sound louder) */
    }
    if ((act >> PF_BLKO) & 1u)                       /* BLACKOUT: the power falls over its two bars */
        pn.pow = clamp(pn.pow - (int32_t)((n << 15) / ((PN_GROW[PF_BLKO - PF_PRESS] * beat >> 4) + 1u)) - 1, 0, 32768);
    else if (pf.mode != BM_BLACK)
        pn.pow = 32768;
    {   /* BLACKOUT's taps: the window, and (1 - pow^2) samples of delay a sample, W of them a turn */
        int32_t p2 = (pn.pow * pn.pow) >> 15;
        pn.bw = 256u + ((uint32_t)clamp(2 * (32768 - pn.pow), 0, 32768) * 1792u >> 15);
        pn.binc = (uint32_t)(32768 - p2) * (65536u / pn.bw) << 1;
    }
    pn.hamp = pn.pow < 32768 ? (492 * pn_isqrt(32768 - pn.pow)) >> 15 : 0;   /* (0.015 sqrt(1 - pow): -36 dB at most) */
    if (pn.pow < 655)
        pn.hamp = (pn.hamp * 9830) >> 15;
}
static int pn_busy(void) { return pn.on != 0 || pn.tl[0] != 0 || pn.tl[1] != 0; }

/* TUNNEL, before the buses: the mix darker and quieter, the darkened mix into the delay and the reverb */
static __attribute__((noinline)) void perf_tunnel(int32_t *ml, int32_t *mr, int32_t *sd, int32_t *sr, uint32_t n)
{
    uint32_t i;
    int32_t a = pn.lv[PF_TUNL - PF_PRESS], d = (pn.d[PF_TUNL - PF_PRESS] * a) >> 15;
    int32_t c = 29491 - ((27525 * d) >> 15), dry = 32768 - ((26214 * d) >> 15);
    if (!a) {
        pn.tl[0] = pn.tl[1] = 0;
        return;
    }
    for (i = 0; i < n; i++) {
        int32_t x;
        pn.tl[0] += mulq16(ml[i] - pn.tl[0], (uint32_t)c << 1);
        pn.tl[1] += mulq16(mr[i] - pn.tl[1], (uint32_t)c << 1);
        x = mulq16((pn.tl[0] + pn.tl[1]) >> 1, (uint32_t)d << 1);
        sd[i] += x - (x >> 2);
        sr[i] += x;
        ml[i] = pf_mix(ml[i], mulq16(pn.tl[0], (uint32_t)dry << 1), a);
        mr[i] = pf_mix(mr[i], mulq16(pn.tl[1], (uint32_t)dry << 1), a);
    }
}
/* TUNNEL's share of the delay's feedback (fx.c fx_buses lifts it towards 0.7, as ECHO THROW) */
static int32_t pn_tunnel_fb(void) { return (pn.d[PF_TUNL - PF_PRESS] * pn.lv[PF_TUNL - PF_PRESS]) >> 15; }

/* after PHASER: PRESS, PISTON, BUILD, SHORTWAVE, CORRODE (stereo, Q15) */
static __attribute__((noinline)) void perf_punch(int32_t *bl, int32_t *br, uint32_t n)
{
    uint32_t i, inc, q = perf_lfo(4u, n, &inc), on = pn.on;
    const int32_t *lv = pn.lv, *dd = pn.d;
    int32_t div = dd[1] < 9830 ? 1 : dd[1] < 19661 ? 2 : dd[1] < 27853 ? 4 : 8;
    int32_t pdep = 18022 + ((14746 * dd[1]) >> 15), bgain = (19661 * dd[2]) >> 15;   /* (BUILD: 1 + 0.6 d) */
    int32_t shp = 164 + ((983 * dd[6]) >> 15), sdr = 384 + (dd[6] >> 6), sa = (lv[6] * (8192 + ((24576 * dd[6]) >> 15))) >> 15;
    for (i = 0; i < n; i++, q += inc) {
        int32_t l = bl[i], r = br[i];
        if (on & 1u) {                               /* PRESS: down on the beat, back up through it */
            int32_t ph = (int32_t)(q >> 17), rel = clamp((ph * 52851) >> 15, 0, 32768), s, duck, pl, pr;
            s = (((rel * rel) >> 15) * (98304 - 2 * rel)) >> 15;
            duck = 32768 - ((((25559 * dd[0]) >> 15) * (32768 - s)) >> 15);
            pl = (softclip(l + ((l * 19661) >> 15)) * 24600) >> 15;   /* (driven 1.6, back to the mix's level) */
            pr = (softclip(r + ((r * 19661) >> 15)) * 24600) >> 15;
            l = pf_mix(l, (pl * duck) >> 15, lv[0]);
            r = pf_mix(r, (pr * duck) >> 15, lv[0]);
        }
        if (on & 2u) {                               /* PISTON: open the first half of each 1/4 .. 1/32 */
            int32_t gate = (q * (uint32_t)div) >> 31 ? 0 : 32768, g;
            pn.pg += ((gate - pn.pg) * 328) >> 15;
            g = 32768 - (((32768 - pn.pg) * pdep) >> 15);
            l = pf_mix(l, mulq16(l, (uint32_t)g << 1), lv[1]);
            r = pf_mix(r, mulq16(r, (uint32_t)g << 1), lv[1]);
        }
        if (on & 4u) {                               /* BUILD: a two-pole high-pass, rising */
            uint32_t k;
            int32_t y[2];
            for (k = 0; k < 2u; k++) {
                int32_t x = k ? r : l;
                pn.b1[k] += mulq16(x * 256 - pn.b1[k], (uint32_t)pn.bc << 1);
                pn.b2[k] += mulq16(pn.b1[k] - pn.b2[k], (uint32_t)pn.bc << 1);
                y[k] = x - (pn.b2[k] >> 8);
                y[k] += (y[k] * bgain) >> 15;
            }
            l = pf_mix(l, y[0], lv[2]);
            r = pf_mix(r, y[1], lv[2]);
        } else if (i == 0u)
            pn.b1[0] = pn.b1[1] = pn.b2[0] = pn.b2[1] = 0;
        if (on & 64u) {                              /* SHORTWAVE: a narrow band, slowly off; soft static */
            int32_t m = (l + r) >> 1, hi, c, y;
            pn.sph += 3896u;
            c = 7209 - ((3932 * dd[6]) >> 15) + ((osc_sine(pn.sph) * 492) >> 15);
            pn.sh[0] += mulq16(m * 256 - pn.sh[0], (uint32_t)shp << 1);
            hi = m - (pn.sh[0] >> 8);
            pn.so[0] += ((hi - pn.so[0]) * c) >> 15;
            pn.so[1] += ((pn.so[0] - pn.so[1]) * c) >> 15;
            y = (softclip((pn.so[1] * sdr) >> 8) * 18350) >> 15;   /* (1.5 + 2 d; at the mix's level) */
            y += (((int32_t)(pn_rnd() >> 17) - 16384) * ((656 * dd[6]) >> 15)) >> 15;
            l = pf_mix(l, y, sa);
            r = pf_mix(r, y, sa);
        }
        if (on & 128u) {                             /* CORRODE: a held sample of fewer levels, low-passed, crackle */
            int32_t cl, cr;
            if ((pn.cc += 256) >= pn.cdiv) {
                pn.cc -= pn.cdiv;
                pn.ch[0] = ((l * pn.cq8) >> 23) * pn.cstep;
                pn.ch[1] = ((r * pn.cq8) >> 23) * pn.cstep;
            }
            pn.cl[0] += ((pn.ch[0] - pn.cl[0]) * 19661) >> 15;
            pn.cl[1] += ((pn.ch[1] - pn.cl[1]) * 19661) >> 15;
            cl = pn.cl[0];
            cr = pn.cl[1];
            if ((pn_rnd() >> 10) < (uint32_t)pn.ccrk) {
                cl += (int32_t)(pn_rnd() >> 20) - 2048;
                cr += (int32_t)(pn_rnd() >> 20) - 2048;
            }
            cl = (cl * pn.cg) >> 15;
            cr = (cr * pn.cg) >> 15;
            l = pf_mix(l, cl, lv[7]);
            r = pf_mix(r, cr, lv[7]);
        }
        bl[i] = l;
        br[i] = r;
    }
}

/* ---- the buffer effects: SHREDDER, BLACKOUT (perform.c perf_buf_start, perf_buf) --------------------------------- */
#define XS_FRAMES (NTRK * SL_LEN)                    /* SHREDDER: sl_buf as one mono line of 22.05 kHz frames: 16384 */
static void pn_buf_start(uint32_t e)
{
    if (e == PF_SHRD) {
        uint32_t P = beat_samples() >> 2, room = 2u * XS_FRAMES;
        pf.mode = BM_SHRED;
        pn.xs16 = 0;
        pn.xoff = 0;
        pn.xsrc = 0;
        pn.xrev = 0;
        pn.xgo = 0;
        pn.xrec = 0;
        pn.xpool = P ? (room - P) / P : 1u;          /* (the 1/16s that fit behind the one being written) */
        pn.xpool = pn.xpool > 4u ? 4u : pn.xpool;
    } else {                                         /* BLACKOUT: the OCT shifter's taps, its speed falling */
        pf.mode = BM_BLACK;
        pf.len = 0;
        pf.hph = 0x40000000u;
        pf.hinc = 0;
        pn.bl[0] = pn.bl[1] = 0;
        pn.pow = 32768;
    }
}
static inline int32_t xs_at(uint32_t s)              /* (sample s at 44.1 kHz of the line, between frames) */
{
    const int16_t *b = &sl_buf[0][0];
    uint32_t f = s >> 1;
    int32_t a = b[f & (XS_FRAMES - 1u)];
    if (!(s & 1u))
        return a;
    return (a + b[(f + 1u) & (XS_FRAMES - 1u)]) >> 1;
}
/* SHREDDER on one sample: what the 1/16 plays, mono (y). The first 1/16 plays live while it is written, then repeats;
 * once it has grown (d 0.35) it writes again and plays the 1/16s behind it: one of the last two (in pairs), then (d 0.7)
 * any of those the line holds, some backwards */
static __attribute__((noinline)) int pn_shred(int32_t l, int32_t r, int32_t *y)
{
    uint32_t P = pf.P, s;
    int32_t d = pn.d[PF_SHRD - PF_PRESS], v, e;
    if (!P)
        return 0;
    if (pn.xs16 == 0u || pn.xgo) {                   /* write: the mean of a pair, mono, at half (headroom) */
        if (!pf.odd) {
            pf.hl = (l + r) >> 1;
            pf.odd = 1;
        } else {
            int16_t *b = &sl_buf[0][0];
            pf.odd = 0;
            b[pf.wr & (XS_FRAMES - 1u)] = (int16_t)clamp((pf.hl + ((l + r) >> 1)) >> 2, -32768, 32767);
            pf.wr++;
        }
    }
    if (pn.xoff == 0u) {                             /* a new 1/16: what it plays */
        uint32_t h = pn_rnd(), have = pn.xrec < pn.xpool ? pn.xrec : pn.xpool, back;
        if (pn.xs16 && d >= 11469 && !pn.xgo)
            pn.xgo = 1;                              /* (grown: write again from here) */
        if (!have)
            pn.xsrc = 0, pn.xrev = 0;                /* the one it began on, again */
        else {
            back = d < 22938 ? (have > 1u ? 1u + (h & 1u) : 1u) : 1u + h % have;
            pn.xsrc = 2u * pf.wr - back * P;
            pn.xrev = d >= 22938 && (h >> 8) % 3u == 0u;
        }
    }
    s = pn.xrev ? pn.xsrc + P - 1u - pn.xoff : pn.xsrc + pn.xoff;
    e = (int32_t)(pn.xoff < P - 1u - pn.xoff ? pn.xoff : P - 1u - pn.xoff);
    if (pn.xs16 == 0u)
        v = (l + r) >> 1;
    else {
        v = xs_at(s) * 2;
        if (e < SL_RAMP)                             /* (no clicks at the cuts) */
            v = (v * e) >> SL_RAMP_LOG2;
    }
    if (++pn.xoff >= P) {
        pn.xoff = 0;
        pn.xs16++;
        if (pn.xgo)
            pn.xrec++;
    }
    *y = v;
    return 1;
}
/* BLACKOUT's tap at sweep place ph: a delay of 32 + ph * W samples (W, its window: 256 at full power, so it starts
 * 3.6 ms late on average, growing to 2048 by half power: fewer splices as it slows) */
static inline void bk_tap(uint32_t ph, uint32_t W, int32_t *l, int32_t *r)
{
    uint32_t d = (32u << 16) + (ph >> 16) * W, di = d >> 16;
    int32_t f = (int32_t)((d >> 1) & 0x7FFFu);
    const int16_t *p, *q;
    if (di + 1u > pf.len) {
        *l = *r = 0;
        return;
    }
    p = &sl_buf[0][0] + 2u * ((pf.wr - di) & HB_MASK);
    q = &sl_buf[0][0] + 2u * ((pf.wr - di - 1u) & HB_MASK);
    *l = p[0] + (((q[0] - p[0]) * f) >> 15);
    *r = p[1] + (((q[1] - p[1]) * f) >> 15);
}
/* BLACKOUT on one sample: the shifter's two taps at speed pow^2, low-passed, faded, the hum */
static __attribute__((noinline)) void pn_black(int32_t l, int32_t r, int32_t *yl, int32_t *yr)
{
    int32_t p = pn.pow, p2 = (p * p) >> 15, wa = (32768 - osc_sine(pf.hph + 0x40000000u)) >> 1, al, ar, bl, br, sl_, sr_, c, hum;
    uint32_t W = pn.bw;
    bk_tap(pf.hph, W, &al, &ar);
    bk_tap(pf.hph + 0x80000000u, W, &bl, &br);
    sl_ = ((al * wa + bl * (32768 - wa)) >> 15) * 2;
    sr_ = ((ar * wa + br * (32768 - wa)) >> 15) * 2;
    {
        int32_t xl = l >> 1, xr = r >> 1;
        if (pf.len < (uint32_t)SL_RAMP) {
            xl = (xl * (int32_t)pf.len) >> SL_RAMP_LOG2;
            xr = (xr * (int32_t)pf.len) >> SL_RAMP_LOG2;
        }
        pb_put(pf.wr & HB_MASK, xl, xr);
    }
    pf.wr++;
    if (pf.len <= HB_MASK)
        pf.len++;
    pf.hph += pn.binc;
    c = 655 + ((29491 * p2) >> 15);                  /* (0.02 + 0.9 pow^2) */
    pn.bl[0] += ((sl_ - pn.bl[0]) * c) >> 15;
    pn.bl[1] += ((sr_ - pn.bl[1]) * c) >> 15;
    hum = (osc_sine(pn.hum) * pn.hamp) >> 15;
    pn.hum += 4870000u;                              /* (50 Hz) */
    *yl = ((pn.bl[0] * p) >> 15) + hum;
    *yr = ((pn.bl[1] * p) >> 15) + hum;
}
