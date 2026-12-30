// PIZERO-349: commands of our own in BASIC, with the ROMs unchanged. Every
// statement passes BASIC_STATEMENT with the text pointer at its first
// character; basic_word_match says whether one of our words is there.
// docs/basic-commands.md is the reference. Host-tested by test_coco3_boot.
#ifndef BASIC_WORDS_H
#define BASIC_WORDS_H

#include <stdint.h>
#include <string.h>

#define BASIC_STATEMENT 0xADC6      // reached only by jumps and calls
#define BASIC_CHARAD    0xA6        // the text pointer
// The ROM's own bytes at BASIC_STATEMENT: anything else there is
// a program's code, not BASIC.
#define BASIC_STATEMENT_BYTES { 0x27, 0x78, 0x4D }

struct basic_word { const char *text; int id; };   // as BASIC stores it: "\xCE" is DIR

// The id of the word at `at`, and where its arguments start; 0 for none.
// peek(addr) reads the 6809's memory. A name used as a variable (CD=5, CD$,
// CD(1), CDX=5) is not a match.
template <typename Peek>
static int basic_word_match(const struct basic_word *words, int n, Peek peek, uint16_t at, uint16_t *args) {
    for (int i = 0; i < n; i++) {
        const char *t = words[i].text;
        uint16_t p = at;
        while (*t && peek(p) == (uint8_t)*t) { t++; p++; }
        if (*t) continue;
        bool token = (uint8_t)t[-1] >= 0x80;
        uint8_t c = peek(p);
        if (!token && c && c != ':' && c != '"' && c != ' ') continue;
        // A line is at most 255 characters: never run on through memory.
        for (int k = 0; k < 255 && c == ' '; k++) c = peek(++p);
        if (!token && (c == '=' || c == '(')) continue;
        *args = p;
        return words[i].id;
    }
    return 0;
}

#endif
