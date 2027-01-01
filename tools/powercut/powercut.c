// PIZERO-113: the firmware's card library (FatFs) on a pretend card. Each way
// the firmware writes is run once with its sector writes recorded, then the
// power is "cut" after every one of them in turn.
// The swaps and the repair are the firmware's own (src/swap_note.h). The writing
// before them mirrors src/coco_boot.cpp. NOREPAIR=1 leaves the repair out.
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include "ff.h"
#include "diskio.h"
#include "swap_note.h"
#define MB 300
#define NSEC (MB * 2048u)
static BYTE *img; static const char *imgpath;
struct w { LBA_t s; BYTE now[512], was[512]; };
static struct w *j; static int nj, capj, rec;
DSTATUS disk_initialize(BYTE d) { (void)d; return 0; }
DSTATUS disk_status(BYTE d) { (void)d; return 0; }
DRESULT disk_read(BYTE d, BYTE *b, LBA_t s, UINT n) { (void)d; memcpy(b, img + s * 512, n * 512); return RES_OK; }
DRESULT disk_write(BYTE d, const BYTE *b, LBA_t s, UINT n) {
    (void)d;
    for (; n; n--, s++, b += 512) {
        if (rec) {
            if (nj == capj) j = realloc(j, (size_t)(capj = capj ? capj * 2 : 1024) * sizeof *j);
            j[nj].s = s; memcpy(j[nj].was, img + s * 512, 512); memcpy(j[nj].now, b, 512); nj++;
        }
        memcpy(img + s * 512, b, 512);
    }
    return RES_OK;
}
DRESULT disk_ioctl(BYTE d, BYTE c, void *b) {
    (void)d;
    if (c == GET_SECTOR_COUNT) *(LBA_t *)b = NSEC;
    if (c == GET_SECTOR_SIZE) *(WORD *)b = 512;
    if (c == GET_BLOCK_SIZE) *(DWORD *)b = 1;
    return RES_OK;
}
DWORD get_fattime(void) { return (DWORD)(46u << 25 | 12u << 21 | 31u << 16); }
static void undo(int to) { while (nj > to) { nj--; memcpy(img + j[nj].s * 512, j[nj].was, 512); } }

static FATFS fs;
static BYTE pat(int seed, int i) { return (BYTE)(seed * 37 + i * 7 + i / 251); }
static int put_mode(const char *p, int seed, int from, int n, BYTE mode) {
    FIL f; BYTE b[256]; UINT did; int ok = f_open(&f, p, mode) == FR_OK;
    if (!ok) return 0;
    for (int i = from; ok && i < from + n;) { int k = 0; for (; k < 256 && i < from + n; k++, i++) b[k] = pat(seed, i); ok = f_write(&f, b, (UINT)k, &did) == FR_OK && did == (UINT)k; }
    return f_close(&f) == FR_OK && ok;
}
static int put(const char *p, int seed, int n) { return put_mode(p, seed, 0, n, FA_WRITE | FA_CREATE_ALWAYS); }
// 1: exactly this. 0: not there. -1: something else.
static int is(const char *p, int seed, int n) {
    FIL f; static BYTE b[65536]; UINT did;
    FRESULT r = f_open(&f, p, FA_READ);
    if (r == FR_NO_FILE || r == FR_NO_PATH) return 0;
    if (r != FR_OK) return -1;
    int ok = (int)f_size(&f) == n && f_read(&f, b, sizeof b, &did) == FR_OK && (int)did == n;
    for (int i = 0; ok && i < n; i++) ok = b[i] == pat(seed, i);
    f_close(&f); return ok ? 1 : -1;
}
#define P "0:/coco/bas/MY LONG PROGRAM.BAS"
#define T "0:/coco/trash/MY LONG PROGRAM.BAS"
#define OLD 9000
#define NEW 14000
static int save_over(void) { return put(P ".tmp", 2, NEW) && swn_replace(P, T) == FR_OK; }
static int save_new(void) { return put("0:/coco/bas/BRAND NEW ONE.BAS.tmp", 3, NEW) && swn_replace("0:/coco/bas/BRAND NEW ONE.BAS", NULL) == FR_OK; }
static int text_over(void) { return put(P ".tmp", 2, NEW) && swn_replace(P, NULL) == FR_OK; }
static int append(void) { return put_mode(P, 1, OLD, NEW - OLD, FA_WRITE | FA_OPEN_APPEND); }
static int kill_(void) { return swn_rename(P, T) == FR_OK; }
static int wipe(void) { return f_unlink(P) == FR_OK; }
static int mkd(void) { return f_mkdir("0:/coco/bas/A NEW FOLDER") == FR_OK; }
static int dsk(void) { FIL f; BYTE b[256]; UINT d; if (f_open(&f, P, FA_READ | FA_WRITE)) return 0;   // a disk image in a drive
    for (int s = 0; s < 8; s++) { for (int i = 0; i < 256; i++) b[i] = pat(1, s * 1024 + i); f_lseek(&f, (FSIZE_t)s * 1024); f_write(&f, b, 256, &d); } return f_sync(&f) == FR_OK && f_close(&f) == FR_OK; }
static const struct { const char *name; int (*go)(void); int result; } op[] = {   // result: seed*100000+size at P after
    { "SAVE, new file", save_new, 100000 + OLD }, { "SAVE over a file", save_over, 200000 + NEW }, { "editor/settings save", text_over, 200000 + NEW },
    { "OPEN\"A\"", append, 100000 + NEW }, { "KILL (to trash)", kill_, 0 }, { "delete for good", wipe, 0 }, { "MKDIR", mkd, 100000 + OLD }, { "disk image write", dsk, 100000 + OLD } };
#define BY 60
static int by_ok(void) { char p[80]; for (int i = 0; i < BY; i++) { snprintf(p, 80, "0:/coco/bas/Bystander number %02d.BAS", i); if (is(p, 50 + i, 3000 + i * 100) != 1) return 0; } return 1; }
// As it should be after a repair: P whole (or, killed, in the trash), no name
// that shares another's data, and the rest untouched.
static int good(int rs, int rn) {
    FIL f; int a = is(P, 1, OLD), b = rs ? is(P, rs, rn) : 0;
    if (a != 1 && b != 1 && !(a == 0 && !rs && (is(T, 1, OLD) == 1 || rs < 0))) return 0;
    uint32_t p = swn_at(&f, P), t = swn_at(&f, T), m = swn_at(&f, P ".tmp");
    uint32_t n = swn_at(&f, "0:/coco/bas/BRAND NEW ONE.BAS"), nt = swn_at(&f, "0:/coco/bas/BRAND NEW ONE.BAS.tmp");
#define SH(x, y) ((x) && (x) != SWN_NONE && (x) == (y))
    return !SH(p, t) && !SH(p, m) && !SH(t, m) && !SH(n, nt) && by_ok();
}
static int fsck(const char *kind, char *why) {
    char c[900]; int ex = kind[0] == 'e';
    if (!ex) snprintf(c, 900, "/sbin/fsck_msdos -n '%s' 2>&1", imgpath);
    else snprintf(c, 900, "d=$(hdiutil attach -nomount -readonly -noverify -imagekey diskimage-class=CRawDiskImage '%s' | head -1 | awk '{print $1}'); "
        "case \"$d\" in /dev/disk*) /sbin/fsck_exfat -n $d 2>&1; e=$?; hdiutil detach $d >/dev/null; exit $e;; *) echo NO DEVICE; exit 99;; esac", imgpath);
    msync(img, (size_t)NSEC * 512, MS_SYNC);
    FILE *f = popen(c, "r"); char l[300]; why[0] = 0;
    while (fgets(l, 300, f)) if (strncmp(l, "**", 2) && strlen(why) < 800) strcat(why, l);
    return pclose(f) >> 8;
}
int main(int c, char **v) {
    imgpath = v[1]; int ex = c > 2 && !strcmp(v[2], "exfat"), quiet = c > 3;
    int fd = open(imgpath, O_RDWR | O_CREAT | O_TRUNC, 0644); ftruncate(fd, (off_t)NSEC * 512);
    img = mmap(0, (size_t)NSEC * 512, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    static BYTE work[65536]; MKFS_PARM mp = { ex ? FM_EXFAT : FM_FAT32 | 0, 2, 0, 0, 4096 }; mp.fmt |= FM_SFD;
    FRESULT r = f_mkfs("0:", &mp, work, sizeof work); if (r) { printf("mkfs %d\n", r); return 1; }
    int fix = !getenv("NOREPAIR"), pad = getenv("PAD") ? atoi(getenv("PAD")) : 0;
    f_mount(&fs, "0:", 1); f_mkdir("0:/coco"); f_mkdir("0:/coco/bas"); f_mkdir("0:/coco/trash");
    for (int i = 0; i < pad; i++) { char q[60]; snprintf(q, 60, "0:/coco/bas/P%d", i); put(q, 1, 10); snprintf(q, 60, "0:/coco/trash/P%d", i); put(q, 1, 10); }   // move the names along
    char p[80]; for (int i = 0; i < BY; i++) { if (i == BY / 2) put(P, 1, OLD); snprintf(p, 80, "0:/coco/bas/Bystander number %02d.BAS", i); put(p, 50 + i, 3000 + i * 100); }
    char why[1200]; printf("%s: clean card: others ok %d, fsck %d %s\n", ex ? "exFAT" : "FAT32", by_ok(), fsck(ex ? "exfat" : "msdos", why), why);
    rec = 1;
    for (unsigned o = 0; o < sizeof op / sizeof *op; o++) {
        f_mount(&fs, "0:", 1); nj = 0;
        int ok = op[o].go(); int n = nj; struct w *log = malloc((size_t)n * sizeof *log); memcpy(log, j, (size_t)n * sizeof *log); undo(0);
        int cnt[12] = { 0 }, twice = 0, bad2 = 0, bad1 = 0; char first[3][900] = { "", "", "" };
        for (int k = 0; k <= n; k++) {                 // the first k writes reached the card
            int start = nj, del = op[o].go == wipe;
            f_mount(&fs, "0:", 1);
            if (fix) {
                swn_recover();
                int rw = nj - start; struct w *rl = malloc((size_t)(rw + 1) * sizeof *rl); memcpy(rl, j + start, (size_t)rw * sizeof *rl);
                f_mount(&fs, "0:", 1);
                if (!del && !good(op[o].result / 100000, op[o].result % 100000)) bad1++;
                undo(start);
                for (int q = 0; q < rw; q++) {         // and the power goes again during the repair
                    int m = nj; f_mount(&fs, "0:", 1); swn_recover(); f_mount(&fs, "0:", 1);
                    twice++; if (!del && !good(op[o].result / 100000, op[o].result % 100000)) bad2++;
                    undo(m); disk_write(0, rl[q].now, rl[q].s, 1);
                }
                free(rl);
            }
            f_mount(&fs, "0:", 1);
            int rs = op[o].result / 100000, rn = op[o].result % 100000;
            int old = is(P, 1, OLD), nw = rs ? is(P, rs, rn) : 0, tmp = is(P ".tmp", 2, NEW), tr = is(T, 1, OLD);
            if (old == 1 || nw == 1 || (!rs && !old)) cnt[0]++;              // old or new, whole
            else if (old == 0) { cnt[1]++; if (tmp == 1) cnt[2]++; if (tr == 1) cnt[3]++; }
            else cnt[4]++;                                                   // damaged
            if (!by_ok()) cnt[5]++;
            int at = nj;
            if (getenv("PAD")) ; else if (!ex || ((o == 1 || o == 4) && (k < 1 || k > n - 6))) { cnt[11]++; int e = fsck(ex ? "exfat" : "msdos", why); if (e) { cnt[7]++; if (!first[0][0]) snprintf(first[0], 900, "cut %d: %s", k, why); if (strcasestr(why, "cross") || strcasestr(why, "link")) { cnt[10]++; if (!first[1][0]) snprintf(first[1], 900, "cut %d: %s", k, why); } } }
            // Two names for it? Empty the trash (or delete the .tmp), and is it still there?
            if ((old == 1 || nw == 1) && (tr == 1 || tmp == 1)) {
                int m = nj; f_mount(&fs, "0:", 1);
                if (tr == 1) f_unlink(T);
                if (tmp == 1) f_unlink(P ".tmp");
                f_mount(&fs, "0:", 1);
                if (is(P, 1, OLD) != 1 && is(P, 2, NEW) != 1) { cnt[6]++; if (!first[2][0]) snprintf(first[2], 900, "cut %d: deleting the %s copy lost the file\n", k, tr == 1 ? "trash" : ".tmp"); }
                undo(m);
            }
            // Then carry on as the user would: save it again, and two more files.
            f_mount(&fs, "0:", 1);
            int s = put(P ".tmp", 2, NEW) && (f_unlink(T), 1) && (is(P, 1, OLD) == 0 || f_rename(P, T) == FR_OK || f_unlink(P) == FR_OK) && f_rename(P ".tmp", P) == FR_OK;
            s = s && put("0:/coco/bas/LATER1.BAS", 7, 20000) && put("0:/coco/bas/LATER2.BAS", 8, 20000);
            if (!s) cnt[8]++;
            if (!by_ok() || is(P, 2, NEW) != 1 || is("0:/coco/bas/LATER1.BAS", 7, 20000) != 1 || is("0:/coco/bas/LATER2.BAS", 8, 20000) != 1) cnt[9]++;
            undo(start);
            if (k < n) disk_write(0, log[k].now, log[k].s, 1);
        }
        undo(0); free(log);
        printf("%-22s %s %3d cuts: whole %d, NAME MISSING %d (in .tmp %d, old in trash %d), DAMAGED %d, others hurt %d, LOST BY DELETING ITS OTHER NAME %d, fsck says %d of %d (links %d), next save fails %d, hurt later %d; NOT MENDED %d, after a second cut %d of %d\n",
               op[o].name, ok ? "ok" : "FAILED", n + 1, cnt[0], cnt[1], cnt[2], cnt[3], cnt[4], cnt[5], cnt[6], cnt[7], cnt[11], cnt[10], cnt[8], cnt[9], bad1, bad2, twice);
        for (int i = 0; i < 3; i++) if (first[i][0]) printf("      %s", first[i]);
    }
    return 0;
}
