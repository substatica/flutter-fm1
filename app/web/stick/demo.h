/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 flutter contributors */
/* The demo loops, made here from sines and noise, so that nobody's own audio is in them: the manual's screenshots'
 * stick (tests/host/stick_img.c) and the browser emulator's (stick_fs.c). Who includes it has write_file(path, data, n)
 * first. */

/* ---- WAVs ---- */

static uint8_t wb[16 << 20];
static uint32_t at;
#define P16(v) (wb[at++] = (uint8_t)(v), wb[at++] = (uint8_t)((v) >> 8))
#define P32(v) (P16(v), P16((v) >> 16))

static void wav_head(uint32_t ch, uint32_t bits, uint32_t rate, uint32_t n)   /* RIFF, fmt, a LIST to skip, data */
{
    uint32_t fb = ch * bits / 8u;
    memcpy(wb, "RIFF", 4), at = 8, memcpy(wb + at, "WAVE", 4), at += 4;
    memcpy(wb + at, "fmt ", 4), at += 4, P32(16u), P16(1u), P16(ch), P32(rate), P32(rate * fb), P16(fb), P16(bits);
    memcpy(wb + at, "LIST", 4), at += 4, P32(26u), memset(wb + at, 'x', 26), at += 26;
    memcpy(wb + at, "data", 4), at += 4, P32(n * fb);
}

static uint32_t wav_tail(uint32_t ls, uint32_t le)   /* a smpl chunk with one loop [ls, le) if le; the RIFF's size */
{
    if (le) {
        memcpy(wb + at, "smpl", 4), at += 4, P32(60u);
        memset(wb + at, 0, 60);
        wb[at + 28] = 1;
        memcpy(wb + at + 44, (uint8_t[4]){(uint8_t)ls, (uint8_t)(ls >> 8), (uint8_t)(ls >> 16), 0}, 4);
        memcpy(wb + at + 48, (uint8_t[4]){(uint8_t)(le - 1), (uint8_t)((le - 1) >> 8), (uint8_t)((le - 1) >> 16), 0}, 4);
        at += 60;
    }
    wb[4] = (uint8_t)(at - 8), wb[5] = (uint8_t)((at - 8) >> 8), wb[6] = (uint8_t)((at - 8) >> 16), wb[7] = 0;
    return at;
}

/* ---- the demo stick: loops made from sines and noise ---- */

#define TAU 6.283185307179586
#define MAXN (48000 * 12)
static double sl[MAXN], sr[MAXN];
static uint32_t rng = 12345u;

static double noise(void)
{
    rng = rng * 1664525u + 1013904223u;
    return (double)(int32_t)rng / 2147483648.0;
}

static void clear(uint32_t n)
{
    memset(sl, 0, n * sizeof sl[0]);
    memset(sr, 0, n * sizeof sr[0]);
}

/* the loop written as a WAV, its peak at -1 dBFS (mono from sl; stereo from sl and sr) */
static void demo_file(const char *path, uint32_t ch, uint32_t bits, uint32_t rate, uint32_t n, uint32_t ls,
                      uint32_t le)
{
    double peak = 1e-9, g;
    uint32_t i, c;
    for (i = 0; i < n; i++) {
        if (fabs(sl[i]) > peak) peak = fabs(sl[i]);
        if (ch == 2u && fabs(sr[i]) > peak) peak = fabs(sr[i]);
    }
    g = 0.891 / peak;
    wav_head(ch, bits, rate, n);
    for (i = 0; i < n; i++)
        for (c = 0; c < ch; c++) {
            double v = (c ? sr[i] : sl[i]) * g;
            if (bits == 24u) {
                int32_t s = (int32_t)lrint(v * 8388607.0);
                wb[at++] = (uint8_t)s, wb[at++] = (uint8_t)(s >> 8), wb[at++] = (uint8_t)(s >> 16);
            } else {
                int32_t s = (int32_t)lrint(v * 32767.0);
                P16((uint32_t)s);
            }
        }
    write_file(path, wb, wav_tail(ls, le));
}

/* a slow chord of detuned saws, swelling in and out (stereo; a loop from 1 s to 7 s in its smpl chunk) */
static void demo_pad(void)
{
    static const double f[6] = {110.0, 164.81, 196.0, 246.94, 261.63, 329.63};
    uint32_t n = 44100 * 8, i, v, h;
    double lpl = 0, lpr = 0;
    clear(n);
    for (i = 0; i < n; i++) {
        double t = i / 44100.0, l = 0, r = 0, env = 0.5 - 0.5 * cos(TAU * i / n);
        for (v = 0; v < 6; v++)
            for (h = 1; h <= 12; h++) {
                l += sin(TAU * f[v] * 1.0015 * h * t + v) / h;
                r += sin(TAU * f[v] * 0.9985 * h * t + 2 * v) / h;
            }
        lpl += 0.18 * (l - lpl), lpr += 0.18 * (r - lpr);
        sl[i] = lpl * env, sr[i] = lpr * env;
    }
    demo_file("/Pad.wav", 2, 16, 44100, n, 44100, 7 * 44100);
}

/* struck FM bells on a pentatonic figure, their rings wrapping round the loop's end */
static void demo_bells(void)
{
    static const double f[8] = {523.25, 659.25, 783.99, 880.0, 1046.5, 783.99, 659.25, 587.33};
    uint32_t n = 44100 * 6, k, i;
    clear(n);
    for (k = 0; k < 8; k++) {
        uint32_t t0 = k * n / 8;
        double a = k % 4 ? 0.6 : 1.0;
        for (i = 0; i < n; i++) {
            double t = i / 44100.0, idx = 3.0 * exp(-t / 0.4);
            sl[(t0 + i) % n] += a * exp(-t / 1.2) * sin(TAU * f[k] * t + idx * sin(TAU * 1.4 * f[k] * t));
        }
    }
    demo_file("/Bells.wav", 1, 16, 44100, n, 0, 0);
}

/* a bass pulse in eighths at 120 bpm, two bars, a note a bar */
static void demo_pulse(void)
{
    uint32_t n = 44100 * 4, k, i, h;
    double lp = 0;
    clear(n);
    for (k = 0; k < 16; k++) {
        uint32_t t0 = k * n / 16;
        double f = k < 8 ? 55.0 : 82.41;
        for (i = 0; i < n / 16; i++) {
            double t = i / 44100.0, s = 0;
            for (h = 1; h <= 15; h += 2)
                s += sin(TAU * f * h * t) / h;
            sl[t0 + i] += s * exp(-t / 0.09);
        }
    }
    for (i = 0; i < n; i++)
        lp += 0.12 * (sl[i] - lp), sl[i] = lp;
    demo_file("/Pulse.wav", 1, 16, 44100, n, 0, 0);
}

/* a low drone, a whole number of cycles of each partial in the loop, beating slowly, three swells */
static void demo_drone(void)
{
    static const double k[5] = {881, 882, 1320, 1762, 2643};   /* cycles in 12 s: 73.42, 73.5, 110, 146.83, 220.25 Hz */
    static const double a[5] = {1.0, 0.8, 0.6, 0.35, 0.2};
    uint32_t n = 44100 * 12, i, p;
    clear(n);
    for (i = 0; i < n; i++) {
        double x = (double)i / n, s = 0;
        for (p = 0; p < 5; p++)
            s += a[p] * sin(TAU * k[p] * x + p);
        sl[i] = s * (0.75 + 0.25 * cos(TAU * 3 * x));
    }
    demo_file("/Drone.wav", 1, 16, 44100, n, 0, 0);
}

static void kick(uint32_t t0, uint32_t n, double a)
{
    uint32_t i;
    double ph = 0;
    for (i = 0; i < 44100 / 2; i++) {
        double t = i / 44100.0, f = 45.0 + 85.0 * exp(-t / 0.04);
        ph += TAU * f / 44100.0;
        sl[(t0 + i) % n] += a * exp(-t / 0.22) * sin(ph);
    }
}

static void snare(uint32_t t0, uint32_t n, double a)
{
    uint32_t i;
    double prev = 0;
    for (i = 0; i < 44100 / 3; i++) {
        double t = i / 44100.0, w = noise(), hp = w - prev;
        prev = w;
        sl[(t0 + i) % n] += a * (0.5 * hp * exp(-t / 0.11) + 0.5 * sin(TAU * 190.0 * t) * exp(-t / 0.06));
    }
}

static void hat(uint32_t t0, uint32_t n, double a, double decay)
{
    uint32_t i;
    double prev = 0;
    for (i = 0; i < 44100 / 4; i++) {
        double t = i / 44100.0, w = noise(), hp = w - prev;
        prev = w;
        sl[(t0 + i) % n] += a * 0.35 * hp * exp(-t / decay);
    }
}

/* two bars at 90 bpm: kick, snare on two and four, eighth hats */
static void demo_beat90(void)
{
    uint32_t n = 235200, beat = n / 8, k;   /* 5.33 s */
    clear(n);
    for (k = 0; k < 16; k++)
        hat(k * beat / 2, n, k % 2 ? 0.6 : 1.0, k % 4 == 3 ? 0.09 : 0.03);
    kick(0, n, 1.0), kick(2 * beat, n, 0.9), kick(5 * beat / 2, n, 0.7);
    kick(4 * beat, n, 1.0), kick(6 * beat, n, 0.9), kick(27 * beat / 4, n, 0.6);
    for (k = 1; k < 8; k += 2)
        snare(k * beat, n, 0.9);
    demo_file("/Drums/Beat 90.wav", 1, 16, 44100, n, 0, 0);
}

/* two bars at 120 bpm: four on the floor, a flammed clap on two and four, sixteenth hats */
static void demo_beat120(void)
{
    uint32_t n = 44100 * 4, beat = n / 8, k;
    clear(n);
    for (k = 0; k < 32; k++)
        hat(k * beat / 4, n, k % 4 == 2 ? 1.0 : 0.45, 0.025);
    for (k = 0; k < 8; k++)
        kick(k * beat, n, 1.0);
    for (k = 1; k < 8; k += 2)
        snare(k * beat, n, 0.5), snare(k * beat + 441, n, 0.4), snare(k * beat + 1102, n, 0.6);
    demo_file("/Drums/Beat 120.wav", 1, 16, 44100, n, 0, 0);
}

/* waves breaking: noise under a moving low-pass, two swells (stereo 24-bit at 48 kHz) */
static void demo_waves(void)
{
    uint32_t n = 48000 * 10, i, k;
    double l1 = 0, l2 = 0, r1 = 0, r2 = 0;
    clear(n);
    for (i = 0; i < n; i++) {
        double env = 0, c, wl = noise(), wr = noise(), mid = noise();
        for (k = 0; k < 2; k++) {
            double t = (double)((i + n - k * n / 2) % n) / 48000.0;
            env += t < 1.6 ? pow(t / 1.6, 2.0) : exp(-(t - 1.6) / 1.4);
        }
        c = 0.02 + 0.25 * env;
        l1 += c * (0.6 * wl + 0.4 * mid - l1), l2 += c * (l1 - l2);
        r1 += c * (0.6 * wr + 0.4 * mid - r1), r2 += c * (r1 - r2);
        sl[i] = l2 * (0.15 + env), sr[i] = r2 * (0.15 + env);
    }
    demo_file("/Field/Waves.wav", 2, 24, 48000, n, 0, 0);
}

static void demo_loops(void)                    /* all of them, at the top and in two folders */
{
    f_mkdir("/Drums");
    f_mkdir("/Field");
    demo_pad();
    demo_bells();
    demo_pulse();
    demo_drone();
    demo_beat90();
    demo_beat120();
    demo_waves();
}
