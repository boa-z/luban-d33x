/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * gen_spectrum -- regenerate media/practice.spectrum.
 *
 * Host tool, not part of the build.  The audio page shows a spectrum, but
 * the player exposes no PCM tap, so the analysis is done ahead of time and
 * shipped as a table -- the same approach the SDK's LVGL music demo takes
 * with its pre-rendered spectrum header.
 *
 * The input is produced on the board, which is where an MP3 decoder lives.
 * A scratch build of test-libmad's player, so nothing in the tree is
 * touched:
 *
 *   $CC -DSAVE_PCM -O2 -o /tmp/mp3player \
 *       source/artinchip/test-libmad/mp3player.c -lmad -lasound -lpthread
 *   adb push /tmp/mp3player /tmp/mp3player
 *   adb shell "cd /tmp && /tmp/mp3player -i /usr/local/aic-qt5-demo/media/practice.mp3"
 *   adb pull /tmp/save.pcm /tmp/practice.pcm
 *
 * Then, on the host:
 *
 *   gcc -O2 -o gen_spectrum gen_spectrum.c -lm
 *   ./gen_spectrum /tmp/practice.pcm media/practice.spectrum
 *
 * Reads raw s16le stereo 44.1 kHz PCM and writes a per-frame, per-band
 * level table:
 *
 *   "SPCT" | uint16 bands | uint16 fps | uint32 frames | uint8 frames*bands
 *
 * Layout follows the usual analyser conventions: log-spaced bands over
 * the audible range, magnitude in dB, and a per-band reference taken from
 * the whole track so every band uses the display's full height instead of
 * the bass drowning everything else out.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define SR       44100
#define CHANNELS 2
#define NFFT     4096
#define BANDS    26
#define FPS      20
#define FMIN     40.0
#define FMAX     16000.0
/* Display window, in dB relative to each band's own average. */
#define DB_LO    (-30.0)
#define DB_HI    (9.0)

static void fft(float *re, float *im, int n)
{
    int i, j, len, k;

    for (i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }

    for (len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * M_PI / (double)len;
        const float wr = (float)cos(ang);
        const float wi = (float)sin(ang);
        for (i = 0; i < n; i += len) {
            float cr = 1.0f, ci = 0.0f;
            for (k = 0; k < len / 2; k++) {
                const float ur = re[i + k], ui = im[i + k];
                const float xr = re[i + k + len / 2];
                const float xi = im[i + k + len / 2];
                const float vr = xr * cr - xi * ci;
                const float vi = xr * ci + xi * cr;
                float ncr;
                re[i + k] = ur + vr;         im[i + k] = ui + vi;
                re[i + k + len / 2] = ur - vr; im[i + k + len / 2] = ui - vi;
                ncr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = ncr;
            }
        }
    }
}

int main(int argc, char **argv)
{
    FILE *fp = NULL;
    short *pcm = NULL;
    long nsamples, nframes, f, b;
    float *window = NULL;
    int *edge = NULL;
    float *band_pow = NULL;  /* nframes * BANDS */
    double *band_mean = NULL;
    unsigned char *out = NULL;
    unsigned char hdr[12];
    int ret;

    if (argc < 3) {
        fprintf(stderr, "usage: analyze <in.pcm> <out.spectrum>\n");
        return 2;
    }

    ret = 1;

    fp = fopen(argv[1], "rb");
    if (!fp) {
        perror(argv[1]);
        goto err;
    }
    fseek(fp, 0, SEEK_END);
    const long bytes = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    pcm = malloc((size_t)bytes);
    if (!pcm) {
        fprintf(stderr, "out of memory\n");
        goto err;
    }
    if (fread(pcm, 1, (size_t)bytes, fp) != (size_t)bytes) {
        fprintf(stderr, "short read\n");
        goto err;
    }
    fclose(fp);
    fp = NULL;

    nsamples = bytes / (CHANNELS * 2);
    const long hop = SR / FPS;
    /* Guarded: an input shorter than one FFT window would otherwise
     * divide into a negative frame count, which the loop below reads as
     * a huge unsigned size. */
    if (nsamples < NFFT) {
        fprintf(stderr, "input too short\n");
        goto err;
    }
    nframes = (nsamples - NFFT) / hop + 1;
    fprintf(stderr, "pcm %ld samples (%.1f s), %ld frames\n",
            nsamples, (double)nsamples / SR, nframes);

    window = malloc(sizeof(float) * NFFT);
    for (b = 0; b < NFFT; b++)
        window[b] = 0.5f - 0.5f * (float)cos(2.0 * M_PI * b / (NFFT - 1));

    /* Log-spaced band edges, in FFT bins. */
    const double bin_hz = (double)SR / NFFT;
    edge = malloc(sizeof(int) * (BANDS + 1));
    for (b = 0; b <= BANDS; b++) {
        const double hz = FMIN * pow(FMAX / FMIN, (double)b / BANDS);
        int bin = (int)floor(hz / bin_hz + 0.5);
        if (bin < 1) bin = 1;
        if (bin > NFFT / 2) bin = NFFT / 2;
        edge[b] = bin;
        if (b > 0 && edge[b] <= edge[b - 1])
            edge[b] = edge[b - 1] + 1;   /* every band gets at least one bin */
    }

    band_pow = malloc(sizeof(float) * (size_t)nframes * BANDS);
    if (!band_pow) {
        fprintf(stderr, "out of memory\n");
        goto err;
    }

    for (f = 0; f < nframes; f++) {
        static float re[NFFT], im[NFFT];
        const short *src = pcm + (size_t)f * hop * CHANNELS;

        for (b = 0; b < NFFT; b++) {
            const float mid = 0.5f * ((float)src[b * CHANNELS]
                                      + (float)src[b * CHANNELS + 1]);
            re[b] = mid * window[b];
            im[b] = 0.0f;
        }
        fft(re, im, NFFT);

        for (b = 0; b < BANDS; b++) {
            float sum = 0.0f;
            int k;
            for (k = edge[b]; k < edge[b + 1]; k++)
                sum += re[k] * re[k] + im[k] * im[k];
            band_pow[(size_t)f * BANDS + b] = sum;
        }
    }

    /* Per-band reference over the whole track: every band then swings
     * around its own average, which is what keeps the top octaves visible
     * next to the bass. */
    band_mean = calloc(BANDS, sizeof(double));
    for (b = 0; b < BANDS; b++) {
        double sum = 0.0;
        long used = 0;
        for (f = 0; f < nframes; f++) {
            const float p = band_pow[(size_t)f * BANDS + b];
            if (p > 0.0f) { sum += p; used++; }
        }
        band_mean[b] = used ? sum / used : 1.0;
    }

    out = malloc((size_t)nframes * BANDS);
    for (f = 0; f < nframes; f++) {
        for (b = 0; b < BANDS; b++) {
            const float p = band_pow[(size_t)f * BANDS + b];
            double db = 10.0 * log10((p + 1e-12) / band_mean[b]);
            double v;
            if (db < DB_LO) db = DB_LO;
            if (db > DB_HI) db = DB_HI;
            v = (db - DB_LO) / (DB_HI - DB_LO) * 255.0;
            out[(size_t)f * BANDS + b] = (unsigned char)(v + 0.5);
        }
    }

    memcpy(hdr, "SPCT", 4);
    hdr[4] = BANDS & 0xff; hdr[5] = (BANDS >> 8) & 0xff;
    hdr[6] = FPS & 0xff;   hdr[7] = (FPS >> 8) & 0xff;
    hdr[8] = (unsigned char)(nframes & 0xff);
    hdr[9] = (unsigned char)((nframes >> 8) & 0xff);
    hdr[10] = (unsigned char)((nframes >> 16) & 0xff);
    hdr[11] = (unsigned char)((nframes >> 24) & 0xff);

    fp = fopen(argv[2], "wb");
    if (!fp) {
        perror(argv[2]);
        goto err;
    }
    fwrite(hdr, 1, sizeof(hdr), fp);
    fwrite(out, 1, (size_t)nframes * BANDS, fp);
    fclose(fp);
    fp = NULL;

    fprintf(stderr, "wrote %s: %ld frames x %d bands\n", argv[2], nframes, BANDS);
    ret = 0;

err:
    /* Release in the reverse order of acquisition. */
    free(out);
    free(band_mean);
    free(band_pow);
    free(edge);
    free(window);
    free(pcm);
    if (fp)
        fclose(fp);

    return ret;
}
