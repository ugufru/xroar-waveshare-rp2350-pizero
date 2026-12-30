// soak_log.cpp: see soak_log.h (PIZERO-201).

#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "ff.h"
#include "f_util.h"
#include "hardware/watchdog.h"
#include "pico/unique_id.h"

#include "soak_log.h"
#include "coco_boot.h"

#define LOG_DIR "0:/coco/log"
#define SOAK_INTERVAL_S 60

static FIL *g_file;             // on the heap only while logging: pizero_wavmeas has no static RAM to spare
static bool g_open;
static char g_path[48];         // the running log's
static uint32_t g_lines;        // telemetry seconds seen since begin

static bool append(const char *text) {
    UINT bw = 0;
    FRESULT fr = f_write(g_file, text, (UINT)strlen(text), &bw);
    if (fr != FR_OK || bw != strlen(text)) {
        Serial.printf("[soak] write failed (%d): logging stops\r\n", fr);
        f_close(g_file); free(g_file); g_file = nullptr;
        g_open = false;
        return false;
    }
    return true;
}

static void sync_now(void) {
    if (!g_open) return;
    uint32_t t0 = micros();
    FRESULT fr = f_sync(g_file);
    watchdog_update();
    if (fr != FR_OK) { Serial.printf("[soak] sync failed (%d)\r\n", fr); f_close(g_file); free(g_file); g_file = nullptr; g_open = false; }
    else if (micros() - t0 > 50000) Serial.printf("[soak] slow sync: %lu us\r\n", (unsigned long)(micros() - t0));
}

extern "C" bool soak_log_begin(const char *fw, const char *env, bool watchdog_reboot,
                               uint32_t freezes, const char *freeze_phase, const char *reset_reason,
                               const char *postmortem) {
    FRESULT fr = f_mkdir(LOG_DIR);
    if (fr != FR_OK && fr != FR_EXIST) { Serial.printf("[soak] cannot create %s (%d)\r\n", LOG_DIR, fr); return false; }
    char path[48];
    FILINFO fi;
    unsigned k;
    for (k = 1; k <= 999; k++) {
        snprintf(path, sizeof path, LOG_DIR "/soak-%03u.txt", k);
        if (f_stat(path, &fi) != FR_OK) break;
    }
    if (k > 999) { Serial.print("[soak] " LOG_DIR " is full\r\n"); return false; }
    if (!g_file) g_file = (FIL *)malloc(sizeof *g_file);
    if (!g_file) { Serial.print("[soak] no memory for the log file\r\n"); return false; }
    fr = f_open(g_file, path, FA_WRITE | FA_CREATE_ALWAYS);
    if (fr != FR_OK) { Serial.printf("[soak] cannot open %s (%d)\r\n", path, fr); free(g_file); g_file = nullptr; return false; }
    g_open = true;
    snprintf(g_path, sizeof g_path, "%s", path);
    g_lines = 0;
    char clock[40], src[24], head[352], board[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
    coco_boot_clock_text(clock, sizeof clock, src, sizeof src);
    pico_get_unique_board_id_string(board, sizeof board);   // PIZERO-208
    // The first line names the format for scripts/soak.py; the rest reads
    // like the serial banner it already understands.
    snprintf(head, sizeof head,
             "=== CoCo Zero soak log, interval %us, clock %s from %s\r\n"
             "=== DATE %.10s\r\n"
             "XRoar on RP2350-PiZero (soak log) fw=%s env=%s boot=%s freezes=%lu last=%s reset=%s board=%s\r\n",
             SOAK_INTERVAL_S, clock, src, clock, fw, env,
             watchdog_reboot ? "watchdog-reboot" : "power-on",
             (unsigned long)freezes, freeze_phase, reset_reason, board);
    if (!append(head)) return false;
    if (postmortem && postmortem[0] && (!append(postmortem) || !append("\r\n"))) return false;   // PIZERO-227
    sync_now();
    Serial.printf("[soak] logging to %s every %u s, clock %s (%s)\r\n", path, SOAK_INTERVAL_S, clock, src);
    return g_open;
}

extern "C" void soak_log_tick(const char *run_line, const char *aud_line) {
    if (!g_open) return;
    if (g_lines++ % SOAK_INTERVAL_S != 0) return;
    char clock[40], src[24], stamp[64];
    coco_boot_clock_text(clock, sizeof clock, src, sizeof src);
    // "[HH:MM:SS.000]" is the shape scripts/soak.py record writes, so the
    // analyser reads both; the date rides on its own line when it changes.
    static char last_date[11];
    if (strncmp(last_date, clock, 10) != 0) {
        snprintf(last_date, sizeof last_date, "%.10s", clock);
        snprintf(stamp, sizeof stamp, "=== DATE %s\r\n", last_date);
        if (!append(stamp)) return;
    }
    uint32_t up = millis() / 1000u;
    snprintf(stamp, sizeof stamp, "[%.8s.000] up=%lu:%02lu:%02lu ", clock + 11,
             (unsigned long)(up / 3600u), (unsigned long)((up / 60u) % 60u), (unsigned long)(up % 60u));
    if (!append(stamp) || !append(run_line) || !append("\r\n")) return;
    if (aud_line && aud_line[0]) {
        snprintf(stamp, sizeof stamp, "[%.8s.000] ", clock + 11);
        if (!append(stamp) || !append(aud_line) || !append("\r\n")) return;
    }
    sync_now();
}

extern "C" bool soak_log_active(void) { return g_open; }

extern "C" bool soak_log_is(const char *path) { return g_open && !strcasecmp(path, g_path); }
extern "C" void soak_log_release(void) { if (g_open) f_close(g_file); }
extern "C" void soak_log_resume(void) {
    if (!g_open) return;
    FRESULT fr = f_open(g_file, g_path, FA_WRITE | FA_OPEN_APPEND);
    if (fr == FR_OK) return;
    Serial.printf("[soak] cannot reopen %s (%d): logging stops\r\n", g_path, fr);
    free(g_file); g_file = nullptr;
    g_open = false;
}

// PIZERO-208: the card keeps a list of the boards it has been in. A line is
// added only when this board differs from the last one listed, so a card
// that stays put is never written; one that moves gains one short line.
extern "C" void soak_log_note_board(const char *fw) {
    static const char path[] = LOG_DIR "/boards.txt";
    char board[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
    pico_get_unique_board_id_string(board, sizeof board);
    FIL f;
    char tail[128] = "";
    if (f_open(&f, path, FA_READ) == FR_OK) {
        // The last line fits in the final 127 bytes; take the last serial there.
        FSIZE_t size = f_size(&f);
        UINT got = 0;
        f_lseek(&f, size > sizeof tail - 1 ? size - (sizeof tail - 1) : 0);
        f_read(&f, tail, sizeof tail - 1, &got);
        tail[got] = '\0';
        f_close(&f);
    }
    // Each line is "<time> board=<serial> fw=<version>"; find the last board=.
    const char *last = nullptr;
    for (const char *p = strstr(tail, "board="); p; p = strstr(p + 1, "board=")) last = p + 6;
    if (last && strncmp(last, board, strlen(board)) == 0) return;
    FRESULT fr = f_mkdir(LOG_DIR);
    if (fr != FR_OK && fr != FR_EXIST) return;
    if (f_open(&f, path, FA_WRITE | FA_OPEN_APPEND) != FR_OK) {
        Serial.printf("[boot] cannot write %s\r\n", path);
        return;
    }
    char clock[40], src[24], line[128];
    coco_boot_clock_text(clock, sizeof clock, src, sizeof src);
    snprintf(line, sizeof line, "%s board=%s fw=%s\r\n", clock, board, fw);
    UINT bw = 0;
    f_write(&f, line, (UINT)strlen(line), &bw);
    f_close(&f);
    Serial.printf("[boot] card is new to this board: noted in %s\r\n", path);
}
