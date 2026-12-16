/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* MIDI in (docs/DESIGN.md §6; the manual's part 10 is its tables): from the TRS jack, which works with the stick in,
 * and from the USB port's computer (or a USB-MIDI device on it), all of it the same.
 *   - Start, Stop and Continue (no channel): every tape from its loop's start, stopped, or on from where it is. At
 *     once (MIDI_MOTOR), not at the MOTOR setting's glide, as the machine sending them is in time. Acted on between
 *     the screen's strips too (app_blit_gap), so a frame being drawn does not hold them up.
 *   - Five channels from MIDI CHANNELS' on: a tape each, then one for what the four share. Control changes set a
 *     value outright (a dial turned after goes on from there), a program change puts one of the rack's tapes on its
 *     deck, and the pitch bend bends the speed, never kept as the deck's own (nor in the session). Locked, a tape's
 *     play, speed, reverse, rewind and bend are the transport's, as its buttons are.
 *   - Not taken, on purpose: clearing everything, dubs, the library, the USB port, and controllers 120 and up
 *     (reset and all notes off, which some sequencers send on their every stop).
 * Main loop only. Part of the unity build: app.c includes it, after the buttons' own functions */

#define MIDI_Q 64u                              /* channel messages waiting for the main loop */
#define MIDI_SNAP_MS 60u                        /* a Start's or a Stop's motor is MIDI_MOTOR this long */
#define MIDI_LOOP_MS 20u                        /* loop points wait this long, so a START and an END sent together are
                                                 * set together (and a dial's sweep sets them so often at most) */
#define MIDI_DRAW_MS 33u
enum { MI_OFF, MI_TRANSPORT, MI_ALL, NMI };     /* MIDI IN (cfg.midi) */
#define MIDI_SHARED TP_DECKS                    /* (the fifth channel) */

static struct {
    uint32_t q[MIDI_Q], qw, qr;
    uint32_t n;                                 /* messages so far (the clock's are not counted) */
    uint32_t last;                              /* the last one: its packet (its port in byte 0) */
    uint32_t clocks;
    uint32_t log_at, log_n;                     /* messages not logged yet: the last's plat_ms | 1; n then */
    uint32_t start_t, start_ms;                 /* a Start waiting for the decks' pages: since; the last one's wait */
    uint32_t loop_at, draw_at;
    uint8_t start;                              /* (a Start waiting) */
    uint8_t loop, at[TP_DECKS][2];              /* loop points to set: the decks; START and END, v + 1 (0: no) */
    uint8_t back;                               /* the way a speed of 0 was going (bit k; MIDI_SHARED the lock's) */
    uint8_t dirty, draw;                        /* values to apply; to draw: 1 the dials, 2 the cassettes too */
} md;

static void midi_rest(void)                     /* no bend, nothing waiting (MIDI IN or its channels changed) */
{
    uint32_t k;
    for (k = 0; k <= TP_DECKS; k++)
        md_bend[k] = 1.0f;
    md_bend_lk = 1.0f;
    md.start = md.loop = 0;
    md.qr = md.qw;
}

/* ---------------------------------------------------------------------------------------- the transport --- */
static uint32_t midi_run(int on)                /* every tape plays, or stops, at once: how many there are */
{
    uint32_t k, n = 0;
    md.start = 0;
    for (k = 0; k < TP_DECKS; k++)
        if (eng.deck[k].loaded) {
            st.play[k] = (uint8_t)(on != 0);
            n++;
        }
    if (st.lk && n)
        st.lk_play = (uint8_t)(on != 0);
    md_snap = plat_ms() | 1u;
    apply();
    dl.next = plat_ms() + 1000u;
    ui.redraw = 1;
    return n;
}

static void midi_started(void)                  /* a Start: the decks at their loops' starts, they all go */
{
    uint32_t n;
    md.start_ms = plat_ms() - md.start_t;
    n = midi_run(1);
    dbg_log("MIDI Start: %u tapes, from their starts %u ms after it", n, md.start_ms);
}

static void midi_transport(uint32_t b)
{
    uint32_t k, n = 0;
    for (k = 0; k < TP_DECKS; k++)
        n += eng.deck[k].loaded;
    app_say(b == 0xFAu ? "MIDI START" : b == 0xFBu ? "MIDI CONTINUE" : "MIDI STOP", n ? "" : "NO TAPES");
    if (!n) {
        md.start = 0;
        return;
    }
    if (b == 0xFAu) {                           /* (their pages there read first: paused ones wait for them, so every
                                                 * tape starts on its first sample) */
        tp_rewind(&eng);
        md.start = 1;
        md.start_t = plat_ms();
        return;
    }
    midi_run(b == 0xFBu);
    dbg_log("MIDI %s: %u tapes", b == 0xFBu ? "Continue" : "Stop", n);
}

/* ------------------------------------------------------------------------------------- channel messages --- */
static uint8_t midi_pct(uint32_t v, uint32_t most) { return (uint8_t)((v * most + 63u) / 127u); }   /* 0 .. most */

static int32_t midi_mid(uint32_t v, int32_t mid)   /* 64 the middle, 0 nothing, 127 twice it (PAN, FILTER, SPEED) */
{
    return v <= 64u ? ((int32_t)v * mid + 32) / 64 : mid + (((int32_t)v - 64) * mid + 31) / 63;
}

/* a speed set outright, hundredths, or the way it goes: k's, or (MIDI_SHARED) the lock's transport's. v: the new
 * size, -1 as it is; back: 1 backwards, 0 forwards, -1 as it goes */
static void midi_speed(uint32_t k, int32_t v, int back)
{
    int32_t was = k == MIDI_SHARED ? st.lk_speed : st.speed[k];
    if (back < 0)
        back = was ? was < 0 : (int)(md.back >> k & 1u);
    md.back = (uint8_t)((md.back & ~(1u << k)) | (uint32_t)back << k);
    v = v < 0 ? (was < 0 ? -was : was) : v;
    if (k == MIDI_SHARED) {
        v = clamp(v, 0, lock_most());
        st.lk_speed = (int16_t)(back ? -v : v);
        lock_speeds();
    } else {
        if (v != (was < 0 ? -was : was))        /* (only turned round: the speed as it was, to the last digit) */
            st.trim[k] = 1.0f;
        st.speed[k] = (int16_t)(back ? -v : v);
    }
    md.dirty = 1;
    md.draw |= 2u;
}

/* deck k's tape's START and END as sent last, a place of 128 along the tape (END's the end of it: 127 is the tape's).
 * Both sent together are set together, whichever way the loop moves (END, START, END again: each stops short of the
 * other). START moved, or the head left outside, the tape goes to its new start: the tape changed for itself
 * (tp_change), as a point can be anywhere on it, so the old loop plays on till the new one's pages are read */
static void midi_loop(uint32_t k)
{
    uint32_t r = st.tape[k], len, i, j, was;
    uint8_t *at = md.at[k];
    if (!eng.deck[k].loaded || (st.going >> k & 1u))
        return;
    len = rack[r].len;
    was = st.lstart[r];
    for (j = 0; j < 3u; j++) {
        uint32_t end = j != 1u, v = end ? at[1] : at[0] - 1u;
        if (at[end] && !loop_put(r, end ? D_END : D_START, (int32_t)((len >> 7) * v + ((len & 127u) * v >> 7))))
            return;
    }
    for (i = 0; i < TP_DECKS; i++) {            /* (every deck on that tape; a change to another cued: it goes first) */
        const tp_deck_t *d = &eng.deck[i];
        if (st.tape[i] == r && d->loaded && !(st.going >> i & 1u) && rack_of(d) == r && (st.lstart[r] != was ||
            d->pos < (int32_t)st.lstart[r] || d->pos >= (int32_t)st.lend[r])) {
            tp_tape_t t = rack_tape(r);
            tp_change(&eng, i, &t, TP_CHANGE_NOW, st.lstart[r], st.lend[r]);
        }
    }
    if (k == st.sel) {                          /* (EDIT: the waveform zoomed in round it, as a dial's turn does) */
        zoom.until = plat_ms() + 2000u;
        zoom.end = at[1] != 0u;
    }
    md.dirty = 1;                               /* (apply: after tp_change) */
    md.draw |= 2u;
}

static void midi_program(uint32_t k, uint32_t r)   /* deck k onto the rack's tape r (127: emptied) */
{
    char t[8], s[24];
    uint32_t n;
    tape_word(t, k);
    if (ui.picking && ui.pick_deck == k)        /* (the TAPE dial turning: this is the later word) */
        ui.picking = 0;
    if (r == 127u) {
        if (eng.deck[k].loaded && !(st.going >> k & 1u)) {
            deck_empty(k);
            dbg_log("tape %u emptied (MIDI)", k + 1u);
            app_say(t, "EMPTY");
        }
        md.dirty = 1;
    } else {
        n = cat(s, 0, sizeof s, r < rack_n ? "" : "NO TAPE ");
        n = cat_u(s, n, sizeof s, r + 1u);
        if (r < rack_n) {
            n = cat(s, n, sizeof s, " ");
            cat(s, n, sizeof s, rack_name(r));
        }
        if (r >= rack_n || r != st.tape[k] || !eng.deck[k].loaded)
            app_say(t, s);                      /* (the one it is on already: nothing said) */
        change_tape(k, r);
    }
    md.draw |= 2u;
}

static void midi_cc_tape(uint32_t k, uint32_t c, uint32_t v)
{
    static const uint8_t SET[][2] = {{1, S_WOBBLE}, {7, S_LEVEL},   {10, S_PAN},    {24, S_WOW},  {25, S_FLUTTER},
                                     {26, S_AGE},   {27, S_SAT},    {28, S_DAMAGE}, {74, S_FILTER}, {91, S_VERB},
                                     {93, S_CHORUS}, {94, S_ECHO},  {95, S_FLANGE}};
    uint32_t i, on = v >= 64u, who = st.lk ? MIDI_SHARED : k;
    for (i = 0; i < sizeof SET / sizeof SET[0]; i++)
        if (SET[i][0] == c) {
            i = SET[i][1];
            st.set[k][i] = i == S_PAN || i == S_FILTER ? (uint8_t)midi_mid(v, 50) : midi_pct(v, 100u);
            md.dirty = 1;
            md.draw |= 1u;
            return;
        }
    switch (c) {
    case 20:
        midi_speed(who, midi_mid(v, 100), -1);
        break;
    case 21:
        midi_speed(who, -1, (int)on);
        break;
    case 22:
    case 23:
        md.at[k][c - 22u] = (uint8_t)(v + 1u);  /* (set by the pump: midi_loop) */
        if (!md.loop)
            md.loop_at = plat_ms();
        md.loop |= (uint8_t)(1u << k);
        break;
    case 80:                                    /* (the MOTOR's glide, as PLAY's) */
        if (st.lk ? st.lk_play != on : eng.deck[k].loaded && st.play[k] != on)
            tape_play(k, (int)on);
        break;
    case 81:
        if (st.mute[k] != on)
            tape_mute(k, (int)on);
        break;
    case 82:
        if (soloed(k) != (int)on)
            solo_set(k, (int)on);
        break;
    case 83:
        if (on && st.lk)
            rewind_all();
        else if (on && eng.deck[k].loaded)
            tp_seek(&eng, k, st.speed[k] < 0 ? st.lend[st.tape[k]] - 1u : st.lstart[st.tape[k]]);
        break;
    default:
        break;
    }
}

static void midi_cc_shared(uint32_t c, uint32_t v)
{
    uint32_t on = v >= 64u, k;
    if (c == 102u) {                            /* (ms: 20 to the longest there is room for) */
        uint32_t most = (uint32_t)(fx_echo_max() * 1000.0f);
        st.time_ms = (uint16_t)(20u + ((most > 20u ? most - 20u : 0u) * v + 63u) / 127u);
    } else if (c >= 103u && c < 103u + NFXS) {  /* (st.fxs, in its order) */
        st.fxs[c - 103u] = midi_pct(v, c == 103u ? 105u : 100u);
    } else {
        switch (c) {
        case 20:                                /* (locked: unlocked, each tape has its own) */
            if (st.lk)
                midi_speed(MIDI_SHARED, midi_mid(v, 100), -1);
            break;
        case 21:
            if (st.lk)
                midi_speed(MIDI_SHARED, -1, (int)on);
            break;
        case 80:
            all_play((int)on);
            break;
        case 81:
            if (st.lk != on)
                lock_set((int)on);
            break;
        case 82:
            for (k = 0; k < TP_DECKS && on; k++)
                st.mute[k] = 0;
            md.dirty = 1;
            md.draw |= 2u;
            break;
        case 83:
            if (on)
                rewind_all();
            break;
        default:
            break;
        }
        return;
    }
    md.dirty = 1;
    md.draw |= 1u;
}

static void midi_bend(uint32_t k, uint32_t v)   /* 0 .. 16383: two semitones either way (8192 none) */
{
    float f = v == 8192u ? 1.0f : fm_exp2f(((float)v - 8192.0f) * (1.0f / (6.0f * 8192.0f)));
    md_bend[k] = f;                             /* (the shared channel's: every tape's) */
    md_bend_lk = f;                             /* (locked: the last one sent, whoever's) */
    md.dirty = 1;
}

static void midi_message(uint32_t p)
{
    uint32_t s = p >> 8 & 0xF0u, d1 = p >> 16 & 0x7Fu, d2 = p >> 24 & 0x7Fu,
             k = (p >> 8 & 0xFu) - cfg.midi_ch;  /* (below the first: huge) */
    if (cfg.midi != MI_ALL || k > MIDI_SHARED)
        return;
    if (s == 0xB0u && k == MIDI_SHARED)
        midi_cc_shared(d1, d2);
    else if (s == 0xB0u)
        midi_cc_tape(k, d1, d2);
    else if (s == 0xC0u && k < TP_DECKS)
        midi_program(k, d1);
    else if (s == 0xE0u)
        midi_bend(k, d2 << 7 | d1);
}

/* --------------------------------------------------------------------------------------------- the pump --- */
static void midi_take(void)                     /* what has come: Start, Stop and Continue done, the rest queued */
{
    uint32_t p, s;
    int port = PORT_USB;
    while (md.qw - md.qr < MIDI_Q && plat_midi_in(&p, &port)) {
        s = p >> 8 & 0xFFu;
        if (s == 0xF8u) {
            md.clocks++;                        /* (the clock: nothing follows it yet) */
            if (md.clocks == 1u)
                md.draw |= 4u;
            continue;
        }
        if (s < 0x80u || (s >= 0xF0u && (s < 0xFAu || s > 0xFCu)))
            continue;
        md.n++;
        md.last = (p & 0xFFFFFF00u) | (uint32_t)port;
        md.draw |= 4u;
        if (s >= 0xFAu) {
            if (cfg.midi != MI_OFF)
                midi_transport(s);
        } else {
            md.q[md.qw++ % MIDI_Q] = p;
            md.log_at = plat_ms() | 1u;
        }
    }
    if (md.start && !eng.rewind)                /* (the engine has them all at their starts) */
        midi_started();
}

static uint32_t midi_text(char *t, uint32_t max)   /* the last message, for the settings page and the log */
{
    uint32_t s = md.last >> 8 & 0xFFu, d1 = md.last >> 16 & 0x7Fu, d2 = md.last >> 24 & 0x7Fu, n;
    if (!md.n)
        return cat(t, 0, max, md.clocks ? "CLOCK" : "NOTHING YET");
    switch (s & 0xF0u) {
    case 0x80:
    case 0x90:
        n = cat_u(t, cat(t, 0, max, "NOTE "), max, d1);
        return cat(t, n, max, (s & 0xF0u) == 0x90u && d2 ? " ON" : " OFF");
    case 0xB0:
        n = cat_u(t, cat(t, 0, max, "CC "), max, d1);
        return cat_u(t, cat(t, n, max, " = "), max, d2);
    case 0xC0:                                  /* (from 1, as the rack's places are) */
        return cat_u(t, cat(t, 0, max, "PROGRAM "), max, d1 + 1u);
    case 0xE0: {                                /* (% of the wheel) */
        int32_t b = ((int32_t)(d2 << 7 | d1) - 8192) * 100 / 8191;
        return cat_u(t, cat(t, 0, max, b < 0 ? "BEND -" : "BEND "), max, (uint32_t)(b < 0 ? -b : b));
    }
    case 0xF0:
        return cat(t, 0, max, s == 0xFAu ? "START" : s == 0xFBu ? "CONTINUE" : "STOP");
    default:
        return cat(t, 0, max, "PRESSURE");
    }
}

static uint32_t midi_from(char *t, uint32_t max)   /* where it came from: its channel, the jack or USB */
{
    uint32_t s = md.last >> 8 & 0xFFu, c = s & 0xFu, n;
    const char *port = (md.last & 0xFFu) == PORT_TRS ? "MIDI IN jack" : "USB";
    if (!md.n)
        return cat(t, 0, max, md.clocks ? "Only its clock so far" : "The last message in");
    if (s >= 0xF0u)
        return cat(t, 0, max, port);
    n = cat_u(t, cat(t, 0, max, "Channel "), max, c + 1u);
    if (c - cfg.midi_ch > MIDI_SHARED)
        return cat(t, n, max, ": not flutter's");
    return cat(t, cat(t, n, max, ", "), max, port);
}

static void midi_pump(int gap)                  /* every pass of the main loop; gap: between the screen's strips, the
                                                 * transport alone */
{
    uint32_t now, k;
    if (!ready)
        return;
    midi_take();
    if (gap)
        return;
    while (md.qr != md.qw)
        midi_message(md.q[md.qr++ % MIDI_Q]);
    now = plat_ms();
    if (md_snap && (int32_t)(now - md_snap) >= (int32_t)MIDI_SNAP_MS) {   /* (the motor the MOTOR setting's again) */
        md_snap = 0;
        md.dirty = 1;
    }
    if (md.loop && now - md.loop_at >= MIDI_LOOP_MS) {
        for (k = 0; k < TP_DECKS; k++)
            if (md.loop >> k & 1u) {
                midi_loop(k);
                md.at[k][0] = md.at[k][1] = 0;
            }
        md.loop = 0;
    }
    if (md.dirty) {
        md.dirty = 0;
        apply();
    }
    if (md.draw && now - md.draw_at >= MIDI_DRAW_MS) {
        md.draw_at = now;
        if (md.draw & 3u)
            ui.redraw_set = 1;
        if (md.draw & 2u)
            ui.redraw = ui.redraw_head = 1;
        if (ui.cfg_on && ui.cfg_top + CFG_ROWS > ST_MONITOR)   /* (the last message shown) */
            ui.redraw_cfg = 1;
        md.draw = 0;
    }
    if (md.log_at && (int32_t)(now - md.log_at) >= 700) {  /* (a run of them, once it rests) */
        char a[20], b[32];
        md.log_at = 0;
        midi_text(a, sizeof a);
        midi_from(b, sizeof b);
        dbg_log("MIDI: %u messages, the last %s (%s)", md.n - md.log_n, a, b);
        md.log_n = md.n;
    }
}

#ifdef PLAT_HOST
static int midi_expect(const char *what, int *got)   /* (app_expect's) */
{
    if (!strcmp(what, "midi_n"))                /* (messages; the last one's bytes; clocks; a Start's wait, ms) */
        *got = (int)md.n;
    else if (!strcmp(what, "midi_last"))
        *got = (int)((md.last >> 8 & 0xFFu) << 16 | (md.last >> 16 & 0xFFu) << 8 | md.last >> 24);
    else if (!strcmp(what, "midi_clocks"))
        *got = (int)md.clocks;
    else if (!strcmp(what, "midi_start_ms"))
        *got = (int)md.start_ms;
    else
        return 0;
    return 1;
}
#endif
