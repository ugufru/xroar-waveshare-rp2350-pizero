// zero_port.h: the Zero port, $FF64-$FF67 (PIZERO-396): how a program asks
// what this machine is and uses the card by file name, with no BASIC and no
// floppy controller. docs/zero-port-proposal.md is the specification. Pure
// logic, host-tested (test/test_zero_port): the registers, the requests and
// their checks. The file work is src/zero_files.h, a step at a time.
#ifndef ZERO_PORT_H
#define ZERO_PORT_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define ZP_BASE    0xFF64u
#define ZP_VERSION 1
#define ZP_REQUEST 24                   // bytes in a request
#define ZP_NAME    128                  // the longest name, with its NUL
#define ZP_RUNNING 0x80
#define ZP_ON      0xFFFFFFFFu          // position: carry on from last time

enum {  // below $80 a command asks; $01-$3F answer one byte and take no request
    ZP_VERSION_Q = 0x01, ZP_MACHINE = 0x10, ZP_RAM = 0x11,
    ZP_HAS_FILES = 0x20, ZP_HAS_SOUND = 0x21, ZP_HAS_MIDI = 0x22, ZP_HAS_CLOCK = 0x23,
    ZP_SPEED = 0x31, ZP_LATE = 0x32,
    ZP_CHART = 0x40, ZP_PROFILE = 0x41, ZP_REPORT = 0x42, ZP_TIME = 0x43,
    ZP_STOP = 0x80, ZP_CLOSEALL = 0x81, ZP_LOG = 0x83,
    ZP_LOAD = 0x90, ZP_SAVE = 0x91, ZP_LIST = 0x92, ZP_STAT = 0x93,
    ZP_OPEN = 0x94, ZP_READ = 0x95, ZP_WRITE = 0x96, ZP_CLOSE = 0x97,
};
enum {  // results
    ZPE_OK = 0, ZPE_UNKNOWN, ZPE_NO_REQUEST, ZPE_BAD_REQUEST, ZPE_BUSY,
    ZPE_NOT_FOUND, ZPE_CARD, ZPE_TOO_BIG, ZPE_MORE, ZPE_STOPPED, ZPE_NO_MEMORY,
    ZPE_PROTECTED, ZPE_FULL, ZPE_IN_USE,                    // PIZERO-401
};

// The CoCo's memory as the 6809 sees it at one moment.
struct zp_map {
    const uint8_t *rd[8];               // each 8 KB, NULL if it cannot be read plainly
    uint8_t *wr[8];                     // NULL for ROM
    uint32_t top;                       // the first address of I/O (or a CoCo 3's $FE00)
    uint8_t *lo, *hi;                   // a CoCo 3's 128 KB, by physical address; else NULL
};

enum { ZP_FOR_READ = 0, ZP_FOR_WRITE, ZP_FOR_APPEND };     // OPEN: bits 1 and 2 of the options

struct zp_host {
    void (*map)(struct zp_map *m);
    uint8_t (*ask)(uint8_t cmd);                            // $10-$3F
    bool (*time)(uint8_t out[7]);                           // year (2 bytes), month, day, hour, minute, second
    void (*log)(const char *text);
};

struct zp_job {                         // a transfer, or the request being answered
    uint8_t cmd;
    bool phys;
    uint8_t mode, file;                 // OPEN's, and which open file
    char name[ZP_NAME];
    uint32_t buf, count, pos, moved;
    uint8_t *status, *done[3], *which;  // in the program's request
    struct zp_map map;
};

struct zero_port {
    const struct zp_host *host;
    uint16_t request;
    uint8_t answer, last;
    uint8_t last_result;                // of the last transfer, for the log
    bool closeall;                      // every open file is to be closed, before anything else
    bool active;                        // job is a transfer that has not ended
    uint32_t serial;                    // counts transfers started, stopped and reset
    struct zp_job job;
};

// buffer: 1, to be filled; 2, to be read.
struct zp_command { uint8_t cmd; bool request; uint8_t buffer; bool name, later; };
static const struct zp_command k_zp_commands[] = {
    { ZP_VERSION_Q, 0, 0, 0, 0 }, { ZP_MACHINE, 0, 0, 0, 0 }, { ZP_RAM, 0, 0, 0, 0 },
    { ZP_HAS_FILES, 0, 0, 0, 0 }, { ZP_HAS_SOUND, 0, 0, 0, 0 }, { ZP_HAS_MIDI, 0, 0, 0, 0 },
    { ZP_HAS_CLOCK, 0, 0, 0, 0 }, { ZP_SPEED, 0, 0, 0, 0 }, { ZP_LATE, 0, 0, 0, 0 },
    { ZP_CHART, 1, 1, 0, 0 }, { ZP_PROFILE, 1, 1, 0, 0 }, { ZP_REPORT, 1, 1, 0, 1 }, { ZP_TIME, 1, 1, 0, 0 },
    { ZP_STOP, 0, 0, 0, 0 }, { ZP_CLOSEALL, 0, 0, 0, 0 }, { ZP_LOG, 1, 0, 1, 0 },
    { ZP_LOAD, 1, 1, 1, 1 }, { ZP_LIST, 1, 1, 1, 1 }, { ZP_STAT, 1, 1, 1, 1 },
    { ZP_SAVE, 1, 2, 1, 1 }, { ZP_OPEN, 1, 0, 1, 1 }, { ZP_READ, 1, 1, 0, 1 }, { ZP_WRITE, 1, 2, 0, 1 }, { ZP_CLOSE, 1, 0, 0, 1 },
};
static inline const struct zp_command *zp_find(uint8_t cmd) {
    for (const auto &c : k_zp_commands) if (c.cmd == cmd) return &c;
    return NULL;
}

// Where byte `a` of the program's memory is, and in *run how many follow it in
// one piece. NULL if it is not RAM.
static inline uint8_t *zp_ram(const struct zp_map *m, bool phys, uint32_t a, uint32_t *run) {
    if (run) *run = 0x2000u - (a & 0x1FFF);
    if (phys) {
        if (!m->lo || a > 0x7FFFF) return NULL;
        return ((a & 0x10000) ? m->hi : m->lo) + (a & 0xFFFF);
    }
    if (a >= m->top) return NULL;
    if (run && *run > m->top - a) *run = m->top - a;
    uint8_t *p = m->wr[a >> 13];
    return p ? p + (a & 0x1FFF) : NULL;
}
// The same to read from, which ROM will do for.
static inline const uint8_t *zp_from(const struct zp_map *m, bool phys, uint32_t a, uint32_t *run) {
    const uint8_t *p = zp_ram(m, phys, a, run);
    return p || phys || a >= m->top || !m->rd[a >> 13] ? p : m->rd[a >> 13] + (a & 0x1FFF);
}
static inline bool zp_all_ram(const struct zp_map *m, bool phys, uint32_t a, uint32_t n, bool rom = false) {
    if (!n || n > (phys ? 0x20000u : 0x10000u)) return false;
    for (uint32_t run; n; a += run, n -= run) {
        if (rom ? !zp_from(m, phys, a, &run) : !zp_ram(m, phys, a, &run)) return false;
        if (run > n) run = n;
    }
    return true;
}
static inline int zp_peek(const struct zp_map *m, uint32_t a) {
    if (a >= m->top || !m->rd[a >> 13]) return -1;
    return m->rd[a >> 13][a & 0x1FFF];
}

// Put bytes in the program's buffer, after those moved so far. False when
// they do not fit; then none are put.
static inline bool zp_put(struct zp_job *j, const void *from, uint32_t n) {
    if (n > j->count - j->moved) return false;
    const uint8_t *f = (const uint8_t *)from;
    while (n) {
        uint32_t run;
        uint8_t *to = zp_ram(&j->map, j->phys, j->buf + j->moved, &run);
        if (!to) return false;
        if (run > n) run = n;
        memcpy(to, f, run);
        f += run; n -= run; j->moved += run;
    }
    return true;
}

static inline void zp_job_end(struct zp_job *j, uint8_t result) {
    *j->done[0] = (uint8_t)(j->moved >> 16);
    *j->done[1] = (uint8_t)(j->moved >> 8);
    *j->done[2] = (uint8_t)j->moved;
    *j->status = result;                // last: the program is watching it
}
// The transfer is over.
static inline void zp_finish(struct zero_port *z, uint8_t result) {
    if (!z->active) return;
    z->active = false;
    z->serial++;
    z->last_result = result;
    zp_job_end(&z->job, result);
}
// The machine is being reset, or taken away: its memory is not touched.
static inline void zp_reset(struct zero_port *z) {
    z->active = false;
    z->closeall = true;
    z->serial++;
    z->request = 0;
    z->answer = z->last = 0;
}

// Read and check the request at z->request into *j. Changes nothing.
static inline uint8_t zp_parse(struct zero_port *z, const struct zp_command *c, struct zp_job *j) {
    if (!z->request) return ZPE_NO_REQUEST;
    memset(j, 0, sizeof *j);
    j->cmd = c->cmd;
    z->host->map(&j->map);
    uint8_t r[ZP_REQUEST];
    uint32_t at = z->request;
    if (!zp_all_ram(&j->map, false, at, ZP_REQUEST)) return ZPE_BAD_REQUEST;
    for (int i = 0; i < ZP_REQUEST; i++) r[i] = *zp_ram(&j->map, false, at + (uint32_t)i, NULL);
    if (r[0] != ZP_REQUEST || (r[1] & ~(c->cmd == ZP_OPEN ? 7 : 1)) || r[21] || r[22] || r[23]) return ZPE_BAD_REQUEST;
    j->phys = r[1] & 1;
    j->mode = r[1] >> 1;
    j->file = r[20];
    if (j->mode > ZP_FOR_APPEND) return ZPE_BAD_REQUEST;
    j->buf = (uint32_t)r[6] << 16 | (uint32_t)r[7] << 8 | r[8];
    j->count = (uint32_t)r[9] << 16 | (uint32_t)r[10] << 8 | r[11];
    j->pos = (uint32_t)r[12] << 24 | (uint32_t)r[13] << 16 | (uint32_t)r[14] << 8 | r[15];
    if (c->buffer && !zp_all_ram(&j->map, j->phys, j->buf, j->count, c->buffer == 2)) return ZPE_BAD_REQUEST;
    if (c->name) {
        uint32_t from = (uint32_t)r[2] << 8 | r[3];
        int k = 0, ch;
        while ((ch = zp_peek(&j->map, from + (uint32_t)k)) > 0) {
            if (k == ZP_NAME - 1) return ZPE_BAD_REQUEST;
            j->name[k++] = (char)ch;
        }
        if (ch < 0 || !k) return ZPE_BAD_REQUEST;
    }
    j->status = zp_ram(&j->map, false, at + 19, NULL);
    j->which = zp_ram(&j->map, false, at + 20, NULL);
    for (int i = 0; i < 3; i++) j->done[i] = zp_ram(&j->map, false, at + 16 + (uint32_t)i, NULL);
    return ZPE_OK;
}

static inline uint8_t zp_ask(struct zero_port *z, uint8_t cmd) {
    return cmd == ZP_VERSION_Q ? ZP_VERSION : z->host->ask(cmd);
}

// A question or an action that is over by the 6809's next instruction.
static inline uint8_t zp_now(struct zero_port *z, struct zp_job *j) {
    uint8_t b[64] = { 0 };
    uint32_t n = 0;
    switch (j->cmd) {
    case ZP_CHART:
        for (const auto &c : k_zp_commands) b[c.cmd >> 3] |= (uint8_t)(1u << (c.cmd & 7));
        n = 32;
        break;
    case ZP_PROFILE:
        for (const auto &c : k_zp_commands) if (c.cmd < 0x40) b[c.cmd] = zp_ask(z, c.cmd);
        n = 64;
        break;
    case ZP_TIME:
        if (!z->host->time(b)) return ZPE_NOT_FOUND;
        n = 7;
        break;
    case ZP_LOG:
        z->host->log(j->name);
        return ZPE_OK;
    }
    if (n <= j->count) { zp_put(j, b, n); return ZPE_OK; }
    zp_put(j, b, j->count);
    return ZPE_TOO_BIG;
}

static inline uint8_t zp_command_now(struct zero_port *z, uint8_t cmd) {
    const struct zp_command *c = zp_find(cmd);
    if (!c) return ZPE_UNKNOWN;
    if (cmd == ZP_STOP) { zp_finish(z, ZPE_STOPPED); return ZPE_OK; }
    if (cmd == ZP_CLOSEALL) { zp_finish(z, ZPE_STOPPED); z->closeall = true; return ZPE_OK; }
    if (!c->request) { z->answer = zp_ask(z, cmd); return ZPE_OK; }
    if (c->later) {
        if (z->active) return ZPE_BUSY;                 // and z->job is in use
        uint8_t e = zp_parse(z, c, &z->job);
        if (e) return e;
        z->active = true;
        z->serial++;
        *z->job.status = ZP_RUNNING;
        return ZPE_OK;
    }
    struct zp_job j;
    uint8_t e = zp_parse(z, c, &j);
    if (!e) zp_job_end(&j, e = zp_now(z, &j));
    return e;
}

static inline bool zp_owns(uint16_t a) { return (a & 0xFFFC) == ZP_BASE; }

static inline uint8_t zp_read(const struct zero_port *z, uint16_t a) {
    switch (a & 3) {
    case 0:  return (uint8_t)((z->active ? ZP_RUNNING : 0) | z->last);
    case 1:  return z->answer;
    case 2:  return 'Z';
    default: return 'R';
    }
}
static inline void zp_write(struct zero_port *z, uint16_t a, uint8_t v) {
    switch (a & 3) {
    case 0: z->last = zp_command_now(z, v); break;
    case 1: break;
    case 2: z->request = (uint16_t)(v << 8 | (z->request & 0xFF)); break;
    case 3: z->request = (uint16_t)((z->request & 0xFF00) | v); break;
    }
}

#endif
