// PIZERO-395: how fast can the card deliver a file in pieces, between the
// emulated frames, while a program runs? For docs/zero-port-proposal.md.
// Only in the pizero_cardbench build. Ctrl-B over serial starts one run: a few
// seconds of each piece size, a line of results for each. Reads only.
#ifndef CARD_BENCH_H
#define CARD_BENCH_H

#include <Arduino.h>
#include <hardware/spi.h>
#include "ff.h"

#define CB_BUF    8192u                  // a CoCo 3 leaves no 16K block of heap
#define CB_FRAMES 240u                   // about 4 s of each
#define CB_SONG   58368u                 // 57K, the largest song
#define CB_CHUNK  2048u                  // the last kind of run: this much at a time ...
#define CB_KEEP   2500                   // ... while the frame has this many us left

// Bytes a frame. 0 reads nothing: what the program does by itself. The last
// reads as many chunks as fit in the time left, which is how LOAD might work.
static const uint32_t k_cb_size[] = { 0, 1024, 2048, 4096, 8192, UINT32_MAX };

static struct {
    bool on;
    FIL f;
    uint8_t *buf;
    unsigned step, frames, reads, late, late_read;
    uint32_t bytes, us, worst, most, under0;
    int32_t slack;
} g_cb;

static void cb_begin_step(uint32_t under) {
    g_cb.frames = g_cb.reads = g_cb.late = g_cb.late_read = 0;
    g_cb.bytes = g_cb.us = g_cb.worst = g_cb.most = 0;
    g_cb.slack = INT32_MAX;
    g_cb.under0 = under;
}

// The largest .MID in /coco/bach, or `other` (drive 0's disk image).
static bool cb_open(const char *other) {
    char path[300] = "";
    FSIZE_t best = 0;
    DIR *d = (DIR *)malloc(sizeof(DIR));
    FILINFO *i = (FILINFO *)malloc(sizeof(FILINFO));
    if (d && i && f_findfirst(d, i, "0:/coco/bach", "*.mid") == FR_OK) {
        for (; i->fname[0]; ) {
            if (i->fsize > best) { best = i->fsize; snprintf(path, sizeof path, "0:/coco/bach/%s", i->fname); }
            if (f_findnext(d, i) != FR_OK) break;
        }
        f_closedir(d);
    }
    free(i); free(d);
    if (!path[0] && other) snprintf(path, sizeof path, "%s", other);
    uint32_t t0 = micros();
    FRESULT r = f_open(&g_cb.f, path, FA_READ);
    Serial.printf("[card] file %s, %lu bytes, open %lu us (%d), card clock %u Hz\r\n", path,
                  r == FR_OK ? (unsigned long)f_size(&g_cb.f) : 0ul, (unsigned long)(micros() - t0), (int)r,
                  (unsigned)spi_get_baudrate(spi1));
    return r == FR_OK && f_size(&g_cb.f) >= 512;
}

static void cb_start(const char *other, uint32_t under) {
    if (g_cb.on) return;
    g_cb.buf = (uint8_t *)malloc(CB_BUF);
    if (!g_cb.buf) { Serial.printf("[card] no memory for %u bytes\r\n", CB_BUF); return; }
    if (!cb_open(other)) { free(g_cb.buf); g_cb.buf = nullptr; return; }
    g_cb.step = 0;
    cb_begin_step(under);
    g_cb.on = true;
}

static uint32_t cb_read(uint32_t n) {
    UINT got = 0;
    uint32_t t0 = micros();
    if (f_tell(&g_cb.f) + n > f_size(&g_cb.f)) f_lseek(&g_cb.f, 0);
    if (f_read(&g_cb.f, g_cb.buf, n, &got) != FR_OK) { Serial.print("[card] read error\r\n"); got = 0; }
    uint32_t t = micros() - t0;
    g_cb.us += t; g_cb.reads++; g_cb.bytes += got;
    if (t > g_cb.worst) g_cb.worst = t;
    return t;
}

// Once a frame, when its other work is done. next_us is when the next is due.
static void cb_frame(uint32_t next_us, uint32_t under) {
    if (!g_cb.on) return;
    uint32_t size = k_cb_size[g_cb.step], t = 0;
    bool was_late = (int32_t)(next_us - micros()) <= 0;       // before reading anything
    if (size == UINT32_MAX) {
        while ((int32_t)(next_us - micros()) > CB_KEEP && t < 16000) t += cb_read(CB_CHUNK);
    } else if (size && size <= f_size(&g_cb.f)) t = cb_read(size);
    if (t > g_cb.most) g_cb.most = t;
    int32_t rem = (int32_t)(next_us - micros());
    if (rem < g_cb.slack) g_cb.slack = rem;
    if (rem <= 0) { if (was_late) g_cb.late++; else g_cb.late_read++; }
    if (++g_cb.frames < CB_FRAMES) return;
    char what[16];
    if (size == UINT32_MAX) snprintf(what, sizeof what, "as fits"); else snprintf(what, sizeof what, "%lu", (unsigned long)size);
    uint32_t per = g_cb.bytes / g_cb.frames;
    Serial.printf("[card] piece %s: %lu bytes a frame, read avg %lu us worst %lu us, frame most %lu us, "
                  "%lu KB/s while reading, late %u by itself %u by reading, slack %ld us, underruns %lu, 57K in %lu frames\r\n",
                  what, (unsigned long)per, (unsigned long)(g_cb.reads ? g_cb.us / g_cb.reads : 0),
                  (unsigned long)g_cb.worst, (unsigned long)g_cb.most,
                  (unsigned long)(g_cb.us ? (uint64_t)g_cb.bytes * 1000000u / g_cb.us / 1024u : 0),
                  g_cb.late, g_cb.late_read, (long)g_cb.slack, (unsigned long)(under - g_cb.under0),
                  (unsigned long)(per ? (CB_SONG + per - 1) / per : 0));
    if (++g_cb.step < sizeof k_cb_size / sizeof *k_cb_size) { cb_begin_step(under); return; }
    f_close(&g_cb.f);
    free(g_cb.buf); g_cb.buf = nullptr;
    g_cb.on = false;
    Serial.print("[card] done\r\n");
}

#endif
