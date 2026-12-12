/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Grigorii Bezborodov */
/* Host test of KRIECHSTROM's SPINE (firmware/src/krst_spine.c through seq.c), by the sound: a bass held a bar (A2 on
 * track 1) and a muted chord (A C E on track 2, so the key heard is A minor), 120 BPM, the pitch of the output measured
 * in each bar:
 *   - off: A2 in every bar; FOLLOW NONE, and a drum part that follows: bit for bit as off;
 *   - on, the default chords (i VI iv v): the bass on A, F, D, E, the nearest way (0, -4, +5, -5 semitones), from the
 *     song's top; BARS 2: a chord each two bars; STEPS 2: i VI i VI;
 *   - KEY set (C): the degrees counted in C (VI: +9 -> -3); the keys' live move (A#: +1) on top of the chord;
 *   - a follower with QNT SEQ in A minor: moved, then onto the scale (A# snaps back to A);
 *   - the key heard: A minor; with the notes of C major: C major;
 *   - stored in the project (G_SYNC, G_INFO, G_MIDI's words, marked), a project before: off, the defaults;
 *   - the pages SCL > SPINE, SPINE 2 (CHORD: the STEP's), and their keys: a key moves the followers, none sounds.
 * krst_spine_test [DEMO_DIR]: the progression as a WAV, off and on. */
#define UI_TEST_NO_MAIN 1
#include "ui_test.c"
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

static int ck(const char *what, int ok)
{
    printf("krst spine: %-82s %s\n", what, ok ? "ok" : "FAIL");
    return ok ? 0 : 1;
}

#define BAR (4u * 22050u)
#define BARS 6u
#define FR (BARS * BAR)
static int32_t *buf;                               /* shared: [render][L R ...] */

typedef struct { int on, key, bars, len, fol, qnt, live, drums, chords[8]; } cfg_t;
static void song_setup(const cfg_t *c)
{
    static const uint8_t A2 = 45, CH[3] = {57, 60, 64};
    track_t *t1 = &trk[0], *t2 = &trk[1];
    uint32_t i;
    memset(trk, 0, sizeof trk);
    host_tracks_init();
    for (i = G_COUNT; i < G_ALL; i++)
        song.g[i] = GP[i].def;
    song.g[G_BPM] = 120;
    song.g[G_DMIX] = 0;                            /* (no delay, no reverb: the bar's pitch alone) */
    if (c->drums) {
        host_drums(&trk[3]);
        for (i = 0; i < 16u; i++) {
            uint8_t d[2], k = 0;
            if (i % 4u == 0u) d[k++] = 36;
            if (i % 2u == 0u) d[k++] = 42;
            put_step(&trk[3], i, k, d, k ? ST_NOTE : ST_REST, 0);
        }
    } else {
        host_preset(t1, 0, 0);
        host_preset(t2, 0, 0);
        for (i = 0; i < 16u; i++) {
            put_step(t1, i, i ? 0u : 1u, &A2, i ? ST_TIE : ST_NOTE, 0);
            put_step(t2, i, i ? 0u : 3u, CH, i ? ST_TIE : ST_NOTE, 0);
        }
        t1->p[P_SGATE] = 127;
        t2->p[P_MUTE] = 1;
        t1->p[P_REV] = t1->p[P_DLY] = t1->p[P_CHOR] = 0;
        if (c->qnt) {
            t1->p[P_QUANT] = 3;                    /* QNT SEQ in A minor */
            t1->p[P_ROOT] = 9;
            t1->p[P_SCALE] = 2;
        }
    }
    song.g[G_SPON] = (int16_t)c->on;
    song.g[G_SPKEY] = (int16_t)c->key;
    song.g[G_SPBARS] = (int16_t)c->bars;
    song.g[G_SPLEN] = (int16_t)(c->len ? c->len : 4);
    song.g[G_SPFOL] = (int16_t)c->fol;
    for (i = 0; i < 8u; i++)
        if (c->chords[0] >= 0)
            song.g[G_SPC0 + i] = (int16_t)c->chords[i];
    sp_live = (int8_t)c->live;
}
static void render(uint32_t s, const cfg_t *c)
{
    pid_t pid = fork();
    if (pid == 0) {
        int32_t o[2 * CTL], *b = buf + (size_t)s * 2u * FR;
        uint32_t t, i;
        song_setup(c);
        transport_req = 1;
        for (t = 0; t < FR; t += CTL) {
            mix_block(o, CTL);
            for (i = 0; i < CTL && t + i < FR; i++)
                b[2u * (t + i)] = o[2 * i], b[2u * (t + i) + 1u] = o[2 * i + 1];
        }
        _exit(0);
    }
    waitpid(pid, 0, 0);
}
static const int32_t *R(uint32_t s) { return buf + (size_t)s * 2u * FR; }
static double dtft(const int32_t *x, uint32_t a, uint32_t e, double f)
{
    double re = 0, im = 0, w = 2 * M_PI * f / FS;
    uint32_t i;
    for (i = a; i < e; i++) {
        double v = (x[2u * i] + x[2u * i + 1u]) * 0.5 * (0.5 - 0.5 * cos(2 * M_PI * (i - a) / (e - a)));
        re += v * cos(w * i), im -= v * sin(w * i);
    }
    return re * re + im * im;
}
/* bar b's pitch: from 70 to 190 Hz (A2 = 110, -5 .. +8 semitones), the frequency whose first three harmonics are the
 * strongest together (so not a harmonic of a lower one), a third of a second from the bar's 0.2 s on (past the attack) */
static double hsum(uint32_t s, uint32_t a, uint32_t e, double f)
{
    return sqrt(dtft(R(s), a, e, f)) + sqrt(dtft(R(s), a, e, 2 * f)) + sqrt(dtft(R(s), a, e, 3 * f));
}
static double bar_hz(uint32_t s, uint32_t b)
{
    uint32_t a = b * BAR + 8000u, e = a + 16384u;
    double f, best = 70, bm = -1, x0, x1;
    for (f = 70; f < 190; f *= 1.0029)             /* (1/20 semitone) */
        if (hsum(s, a, e, f) > bm)
            bm = hsum(s, a, e, f), best = f;
    if (best / 2 >= 70 && hsum(s, a, e, best / 2) > 0.8 * bm)   /* (an octave up the stronger: the note is below) */
        best /= 2;
    x0 = best / 1.0029, x1 = best * 1.0029;
    while (x1 - x0 > 0.01) {
        double c = x1 - 0.382 * (x1 - x0), d = x0 + 0.382 * (x1 - x0);
        if (hsum(s, a, e, c) > hsum(s, a, e, d))
            x1 = d;
        else
            x0 = c;
    }
    return (x0 + x1) / 2;
}
static int bars_are(uint32_t s, const int *semis, char *got, size_t gl)
{
    uint32_t b;
    int ok = 1;
    got[0] = 0;
    for (b = 0; b < BARS; b++) {
        double st = 12.0 * log2(bar_hz(s, b) / 110.0);   /* (the sound's own few cents: as off has them) */
        snprintf(got + strlen(got), gl - strlen(got), "%s%+.1f", b ? " " : "", st);
        ok &= fabs(st - semis[b]) < 0.4;
    }
    return ok;
}
static void wav_out(const char *dir, const char *name, uint32_t s)
{
    char path[512];
    FILE *f;
    uint32_t t;
    snprintf(path, sizeof path, "%s/%s.wav", dir, name);
    if (!(f = fopen(path, "wb")))
        return;
    wav_hdr(f, FR);
    for (t = 0; t < FR; t++)
        wav_put(f, R(s)[2u * t], R(s)[2u * t + 1u]);
    fclose(f);
}

int main(int argc, char **argv)
{
    int bad = 0;
    char what[256], got[128];
    cfg_t c;
    buf = mmap(0, (size_t)12u * 2u * FR * sizeof(int32_t), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    if (buf == MAP_FAILED)
        return 1;
#define CFG(...) (c = (cfg_t){__VA_ARGS__, .chords = {-1}}, &c)
    render(0, CFG(.on = 0, .fol = 3));
    {
        static const int Z[BARS] = {0, 0, 0, 0, 0, 0};
        snprintf(what, sizeof what, "off: A2 in every bar (%s)", (bars_are(0, Z, got, sizeof got), got));
        bad += ck(what, bars_are(0, Z, got, sizeof got));
    }
    render(1, CFG(.on = 1, .fol = 0));
    bad += ck("on, FOLLOW NONE: bit for bit as off", !memcmp(R(0), R(1), 2u * FR * sizeof(int32_t)));
    render(1, CFG(.on = 1, .fol = 3));
    {
        static const int W[BARS] = {0, -4, 5, -5, 0, -4};
        int ok = bars_are(1, W, got, sizeof got);
        snprintf(what, sizeof what, "on: i VI iv v from the top, the bass A F D E the nearest way (%s)", got);
        bad += ck(what, ok);
    }
    render(2, CFG(.on = 1, .fol = 3, .bars = 1));
    {
        static const int W[BARS] = {0, 0, -4, -4, 5, 5};
        int ok = bars_are(2, W, got, sizeof got);
        snprintf(what, sizeof what, "BARS 2: a chord each two bars (%s)", got);
        bad += ck(what, ok);
    }
    render(3, CFG(.on = 1, .fol = 3, .len = 2));
    {
        static const int W[BARS] = {0, -4, 0, -4, 0, -4};
        int ok = bars_are(3, W, got, sizeof got);
        snprintf(what, sizeof what, "STEPS 2: i VI i VI (%s)", got);
        bad += ck(what, ok);
    }
    render(4, CFG(.on = 1, .fol = 3, .key = 1));
    {   /* (the moves are the degrees' distances from the key: KEY names the chords, the keys' moves count from it) */
        static const int W[BARS] = {0, -4, 5, -5, 0, -4};
        int ok = bars_are(4, W, got, sizeof got);
        snprintf(what, sizeof what, "KEY C set: the same moves (the mode as heard) (%s)", got);
        bad += ck(what, ok);
    }
    render(9, CFG(.on = 1, .fol = 3, .key = 1, .live = 3));   /* (KEY C: a key of D# pressed is +3 from it) */
    {
        static const int W[BARS] = {3, -1, 8, -2, 3, -1};
        int ok = bars_are(9, W, got, sizeof got);
        snprintf(what, sizeof what, "KEY C, D# pressed: +3 on each chord (%s)", got);
        bad += ck(what, ok);
    }
    render(5, CFG(.on = 1, .fol = 3, .live = 1));
    {
        static const int W[BARS] = {1, -3, 6, -4, 1, -3};
        int ok = bars_are(5, W, got, sizeof got);
        snprintf(what, sizeof what, "the keys' move (+1) on top of each chord (%s)", got);
        bad += ck(what, ok);
    }
    render(6, CFG(.on = 1, .fol = 3, .live = 1, .qnt = 1));
    {   /* (+1 on each: A# -> A, F# -> F, D# -> D, F stays) */
        static const int W[BARS] = {0, -4, 5, -4, 0, -4};
        int ok = bars_are(6, W, got, sizeof got);
        snprintf(what, sizeof what, "QNT SEQ in A minor: moved, then onto the scale (A# back to A) (%s)", got);
        bad += ck(what, ok);
    }
    render(7, CFG(.on = 0, .drums = 1));
    render(8, CFG(.on = 1, .fol = 15, .drums = 1, .live = 3));
    bad += ck("a drum part never follows: bit for bit as off", !memcmp(R(7), R(8), 2u * FR * sizeof(int32_t)));
    {   /* the key heard */
        static const uint8_t CMAJ[4] = {60, 64, 67, 72};
        cfg_t k = {.on = 1, .fol = 3, .chords = {-1}};
        uint32_t i;
        song_setup(&k);
        sp_detect();
        bad += ck("the key heard from A2 and A C E: A minor", sp_key == 9u && sp_minor == 1u);
        for (i = 0; i < 16u; i++)
            put_step(&trk[1], i, i % 4u ? 0u : 4u, CMAJ, i % 4u ? ST_TIE : ST_NOTE, 0);
        put_step(&trk[0], 0, 1u, &CMAJ[0], ST_NOTE, 0);
        sp_detect();
        bad += ck("  from C E G C: C major", sp_key == 0u && sp_minor == 0u);
        song.g[G_SPFOL] = 0;
        sp_key = 5, sp_minor = 1;
        sp_detect();
        bad += ck("  no follower's notes: the key stays as it was", sp_key == 5u && sp_minor == 1u);
    }
    {   /* stored */
        static project_store_t st;
        project_t q, r;
        uint32_t i;
        int ok = 1;
        ui_power_on();
        song.g[G_SPON] = 1, song.g[G_SPKEY] = 12, song.g[G_SPBARS] = 2, song.g[G_SPLEN] = 7, song.g[G_SPFOL] = 9;
        for (i = 0; i < 8u; i++)
            song.g[G_SPC0 + i] = (int16_t)(6u - i % 7u);
        song.g[G_HAUNT] = 2, song.g[G_HAMT] = 33;
        project_capture(&q);
        ok = ok && proj_pack(&st, &q);
        memset(&r, 0, sizeof r);
        ok = ok && proj_unpack(&r, st.raw, sizeof st.raw);
        for (i = G_SPON; i < G_ALL; i++)
            song.g[i] = 0;
        project_restore_runtime(&r);
        ok = ok && song.g[G_SPON] == 1 && song.g[G_SPKEY] == 12 && song.g[G_SPBARS] == 2 && song.g[G_SPLEN] == 7 &&
             song.g[G_SPFOL] == 9 && song.g[G_HAUNT] == 2 && song.g[G_HAMT] == 33;
        for (i = 0; i < 8u; i++)
            ok = ok && song.g[G_SPC0 + i] == (int16_t)(6u - i % 7u);
        r.g[G_SYNC] = r.g[G_INFO] = 0, r.g[G_MIDI] = 1;   /* (a project before: these words 0 or a value under 0x4000) */
        r.sum = proj_sum(&r);
        project_restore_runtime(&r);
        ok = ok && !song.g[G_SPON] && !song.g[G_SPKEY] && song.g[G_SPLEN] == 4 && song.g[G_SPFOL] == 7 && song.g[G_SPC0 + 1] == 5;
        bad += ck("stored: every setting back (G_SYNC, G_INFO, G_MIDI marked; HAUNT as it was); a project before: off", ok);
    }
    {   /* the pages and their keys */
        int ok, n = 0;
        uint32_t mo;
        ui_power_on();
        go_title("SCL"); frame();
        press(B_SCL); frames(600); press(B_SCL); frames(600);   /* (taps apart: a quick second one locks the layer) */
        ok = str_eq(cur_page()->title, "SPINE") && cur_page()->id[0] == G_SPON && cur_page()->id[3] == G_SPLEN;
        press(B_SCL); frames(600);
        ok &= str_eq(cur_page()->title, "SPINE 2");
        song.g[G_SPSEL] = 3;
        {
            int16_t *vp;
            const param_desc_t *d = page_desc(cur_page(), 1, &vp);
            ok &= vp == &song.g[G_SPC0 + 2] && str_eq(d->label, "CHORD");
            song.g[G_SPC0] = 0, song.g[G_SPC0 + 2] = 3;
            turn(EN_K2, 1); frame();
            ok &= song.g[G_SPC0 + 2] == 4 && song.g[G_SPC0] == 0;   /* (the third step's: IV -> V) */
        }
        bad += ck("the pages: SCL, CHORD, SPINE (ON KEY BARS STEPS), SPINE 2 (STEP, its CHORD, FOLLOW)", ok);
        usb.config = 1; mo = mo_w;
        song.g[G_SPKEY] = 10;                            /* (A) */
        key_down(white(2)); frame();                     /* A3: back to the key */
        ok = !gates() && mo_w == mo && sp_live == 0;
        key_up(white(2)); key_down(white(4)); frame();   /* C4: +3 */
        ok &= !gates() && mo_w == mo && sp_live == 3;
        key_up(white(4)); key_down(black(0)); frame();   /* F#3: -3 */
        ok &= !gates() && sp_live == -3;
        key_up(black(0)); frame();
        bad += ck("  their keys: the followers' move from the key (A: 0, C: +3, F#: -3), no note, no MIDI", ok);
        go_title("ENV"); frame();
        key_down(white(2)); frame();
        ok = gates() > 0;
        key_up(white(2)); frame();
        n = ok;
        bad += ck("  another page: the keys play again", n);
        sp_live = 0;
    }
    if (argc > 1) {
        wav_out(argv[1], "spine_off", 0);
        wav_out(argv[1], "spine_on", 1);
    }
    printf(bad ? "KRST SPINE TEST FAILED\n" : "krst spine: all ok\n");
    return bad ? 1 : 0;
}
