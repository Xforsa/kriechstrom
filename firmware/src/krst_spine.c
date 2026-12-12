/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Grigorii Bezborodov
 * KRIECHSTROM: SPINE, the song's backbone (from KRIECHSTROM for VIBE FM). It names the key the tracks are in (by their
 * notes, or as set), walks a progression of up to eight chords (a step each 1, 2 or 4 bars, from the top of the song)
 * and moves the tracks that follow it to each chord's root as they play: a sequenced note by the chord's distance from
 * the key (and the keys' live move, on its pages), then onto the track's scale when its QNT is SEQ or SEQ+T, else note
 * for note. Nothing stored changes: off, or a track that does not follow, plays as written. The drum kits and the
 * slices never follow. Included by seq.c (spine_block before the tracks' ticks, spine_move in seq_step).
 *   SCL > SPINE: ON, KEY (AUTO: as heard), BARS a step, STEPS; SCL > SPINE 2: STEP, its CHORD, FOLLOW. */

static const uint8_t SP_MAJ[7] = {0, 2, 4, 5, 7, 9, 11}, SP_MIN[7] = {0, 2, 3, 5, 7, 8, 10};
static uint8_t sp_key = 9, sp_minor = 1;          /* as heard (A minor until there are notes enough) */
static volatile uint8_t sp_step;                  /* the step playing */
static volatile int8_t sp_live;                   /* the keys' live move (semitones from the key), on SPINE's pages */
static uint8_t sp_bar, sp_heard;
static uint32_t sp_pos;                           /* samples into the bar, as the steps count them */
static int8_t sp_off;                             /* the followers' move now, semitones (-12 .. 12) */

static int32_t sp_root(void) { return song.g[G_SPKEY] ? song.g[G_SPKEY] - 1 : sp_key; }
static int32_t sp_semis(int32_t deg)              /* a degree's root above the key, the nearest way (-5 .. +6) */
{
    int32_t s = (sp_minor ? SP_MIN : SP_MAJ)[clamp(deg, 0, 6)];
    return s > 6 ? s - 12 : s;
}
/* track t follows: SPINE on, its FOLLOW bit, an engine that plays notes (not a kit, not the slices) */
static int sp_follows(const track_t *t)
{
    const engine_t *e = ENGINES[eng_idx(t->eng_req)];
    return song.g[G_SPON] && (song.g[G_SPFOL] >> trk_index(t) & 1) && !(e->keys && e->keys(t, 0) >= 0);
}

/* the key, as heard: the followers' notes against the 24 keys' profiles (Krumhansl and Kessler, x 100) */
static void sp_detect(void)
{
    static const uint16_t PMAJ[12] = {635, 223, 348, 233, 438, 409, 252, 519, 239, 366, 229, 288};
    static const uint16_t PMIN[12] = {633, 268, 352, 538, 260, 353, 254, 475, 398, 269, 334, 317};
    uint16_t h[12] = {0};
    uint32_t k, i, j, tot = 0, best = 0, r, m;
    for (k = 0; k < NTRK; k++) {
        const track_t *t = &trk[k];
        uint32_t len = (uint32_t)clamp(t->p[P_SLEN], 1, NSTEP);
        if (!(song.g[G_SPFOL] >> k & 1) || drum_track(t))
            continue;
        for (i = 0; i < len; i++)
            if (t->step[i].time == ST_NOTE)
                for (j = 0; j < t->step[i].n && j < 4u; j++)
                    h[t->step[i].note[j] % 12u]++, tot++;
    }
    if (tot < 3u)
        return;                                   /* (too few notes: the key stays) */
    for (m = 0; m < 2u; m++)
        for (r = 0; r < 12u; r++) {
            uint32_t s = 0;
            for (i = 0; i < 12u; i++)
                s += h[(i + r) % 12u] * (m ? PMIN : PMAJ)[i];
            if (s > best)
                best = s, sp_key = (uint8_t)r, sp_minor = (uint8_t)m;
        }
}

/* the key as heard, from the UI loop (not the audio ISR: the scan of every step is long): every 8th frame */
static void spine_poll(void)
{
    if (song.g[G_SPON] && !(sp_heard++ & 7u))
        sp_detect();
}

/* key k (F3 + k) pressed on SPINE's pages: the followers moved there from the key, the nearest way; the key itself: back */
static void spine_key(uint32_t k)
{
    int32_t s = ((int32_t)(53u + k) % 12 - sp_root() + 24) % 12;
    sp_live = (int8_t)(s > 6 ? s - 12 : s);
}

/* an audio block of n samples of the steps' clock (seq_n), before the tracks tick: the step (the next at the bar that
 * ends in this block, so the bar's first notes play it), the move. The bar: sixteen 1/16 steps, counted as a track counts
 * them (the beat's clock drifts from them by a sample's rounding a step) */
static void spine_block(uint32_t n)
{
    int32_t len = clamp(song.g[G_SPLEN], 1, 8), bars = 1 << clamp(song.g[G_SPBARS], 0, 2), off;
    if (!song.g[G_SPON]) {
        sp_off = 0;
        return;
    }
    if (!song.playing)
        sp_bar = 0, sp_step = 0, sp_pos = 0;      /* (stopped: the first chord) */
    else {
        uint32_t bar = 16u * div_samples(2);
        if ((sp_pos += n) >= bar) {
            sp_pos -= bar;
            sp_pos = sp_pos < bar ? sp_pos : 0u;
            if (++sp_bar >= (uint32_t)bars)
                sp_bar = 0, sp_step = (uint8_t)((sp_step + 1u) % (uint32_t)len);
        }
    }
    if (sp_step >= len)
        sp_step = 0;
    off = sp_semis(song.g[G_SPC0 + sp_step]) + sp_live;
    sp_off = (int8_t)(off > 12 ? off - 12 : off < -12 ? off + 12 : off);
}
