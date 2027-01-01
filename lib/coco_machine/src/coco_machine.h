/*
 * coco_machine: the integration glue that turns the vendored XRoar
 * modules (mc6809, mc6883, mc6821, mc6847) into a runnable CoCo 1/2.
 *
 * Public surface is small on purpose: init, advance time by N CPU
 * cycles, read out the VDG palette buffer. Display, keyboard, audio,
 * media and SD wiring all live above this layer.
 */
#ifndef COCO_MACHINE_H_
#define COCO_MACHINE_H_

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COCO_VDG_W 256
#define COCO_VDG_H 192

/* Initialise the machine with a 16 KB ROM image (Color BASIC or
 * Color BASIC + Extended Color BASIC packed into the upper bank).
 * rom_len must be 16384. Returns true on success. */
_Bool coco_machine_init(const uint8_t *rom, size_t rom_len);

/* PIZERO-314: free the machine (parts, event list, RAM) so coco_machine_init
 * can build the other one in place. Settings held here are kept; the
 * cartridge and the disk callbacks must be installed again. */
void coco_machine_shutdown(void);
uint32_t coco_machine_state_hash(void);      // PIZERO-392: to compare a cold start with power-on

/* PIZERO-319: on a CoCo 2 (in a build that can be either machine), the part
 * of the kept 64 KB block the VDG buffer does not use, for a bank-switched
 * cartridge image: *len bytes, or NULL on a CoCo 3. */
uint8_t *coco_machine_cart_room(uint32_t *len);
/* PIZERO-417: how much that is on a CoCo 2 or a CoCo 3, whichever runs now. */
uint32_t coco_machine_cart_lend(_Bool coco3);

/* Install an 8 KB cartridge ROM at $C000-$DFFF (mirror to $E000-$FDFF).
 * Pass NULL to remove. Setting a cart also schedules the periodic CART
 * FIRQ pulse so autobooting carts (DECB) jump to $C000 on next reset. */
void coco_machine_install_cart(const uint8_t *rom8k);

/* PIZERO-139: install a cartridge of `len` bytes (2, 4, 8 or 16 KB, a power
 * of two). It is repeated through $C000-$FEFF, as a real cart that does not
 * decode the upper address lines is. */
void coco_machine_install_cart_sized(const uint8_t *rom, uint32_t len);

/* PIZERO-142: install a bank-switched cartridge of `len` bytes (32 KB to
 * 256 KB, a power of two), in bank 0. Writes to even $FF40-$FF5F addresses
 * switch banks; odd ones reach its SN76489 sound chip (PIZERO-143). The
 * image must stay valid while installed. */
void coco_machine_install_cart_banked(const uint8_t *rom, uint32_t len);
uint32_t coco_machine_cart_csg_writes(void);    /* bytes written to the SN76489 */
uint32_t coco_machine_cart_csg_dropped(void);   /* ...of which too fast, ignored */
/* PIZERO-143: the SN76489 is also available without a GMC, at $FF41 (the
 * odd mirrors of the disk latch), unless switched off here. On by default;
 * the settings page (PIZERO-53) will expose it. */
void coco_machine_csg_always(_Bool on);
void coco_machine_set_ay_carts(_Bool psg, _Bool sym12, _Bool sym12_stereo);   /* PIZERO-149/250/342 */
/* PIZERO-253: every sound source heard at once (else the multiplexer and the
 * sound enable pick, as on the real CoCo); joystick trial values kept out of
 * the sound; and how many trials have been taken out. */
void coco_machine_set_sound_sources(_Bool all);
void coco_machine_set_joystick_quiet(_Bool on);
uint32_t coco_machine_joystick_probes(void);
/* PIZERO-148: the Orchestra-90CC's two DACs at $FF7A/$FF7B, and writes to them. */
void coco_machine_set_orchestra90(_Bool on);

/* PIZERO-287: the MIDI Pak, a 6850 ACIA at $FF6E-$FF6F (the midi_pak
 * setting turns it off). tx_pop takes a byte the CoCo sent; rx_push hands it
 * one, which lands at MIDI's rate. active: software has set the chip up. */
void  coco_machine_set_midi_pak(_Bool on);
/* PIZERO-396: the Zero port at $FF64-$FF67 (zero_port.h). */
struct zero_port; struct zp_host; struct zp_map;
void coco_machine_set_zero_port(const struct zp_host *host, _Bool on);
struct zero_port *coco_machine_zero_port(void);
void coco_machine_zero_map(struct zp_map *m);
_Bool coco_machine_midi_tx_pop(uint8_t *b);
_Bool coco_machine_midi_rx_push(uint8_t b);
_Bool coco_machine_midi_active(void);
void  coco_machine_midi_counters(uint32_t *tx_dropped, uint32_t *rx_dropped);
uint32_t coco_machine_orch_writes(void);
uint32_t coco_machine_ay_writes(void);           /* AY register writes since reset */
uint8_t coco_machine_ay_active(void);            /* bit per AY chip in use */

/* PIZERO-145: runtime switches set from /coco/settings.txt. Each takes
 * effect at once. volume 0-15 (10 = the old fixed level); artifact 0 off
 * (mono PMODE 4), 1 on, 2 swapped phase; the GIME palette and timer can be
 * removed from the bus. set_default(NULL, 0) restores the factory palette,
 * else entries with their mask bit set take the given RGB565 color; it
 * becomes what a reset and the cold reset restore. */
void coco_machine_set_volume(int v);
void coco_machine_set_lowpass(int hz);      /* PIZERO-212: cutoff in Hz, 0 off */
void coco_machine_set_artifact(int mode);
void coco_machine_set_gime_palette(_Bool on);
void coco_machine_set_gime_timer(_Bool on);
/* PIZERO-166: the text font set, VDG_FONT_CLASSIC / _T1 / _T2 (vdg_pack.h). */
void coco_machine_set_font(int font);
/* PIZERO-166: hold true lower case on with the 6847t2 font. */
void coco_machine_set_lowercase(_Bool on);
void coco_machine_pia1b_trace(uint32_t *writes, uint8_t *last, _Bool *ext);
/* PIZERO-190: the 6809's program counter, for locating a guest hang. */
uint16_t coco_machine_cpu_pc(void);
/* PIZERO-191: PIA0 CRB; bit 0 enables the 60 Hz field-sync IRQ. */
uint8_t coco_machine_pia0_crb(void);
/* PIZERO-191: row 0-15 of the text screen as ASCII (FDC_TRACE builds). */
void coco_machine_screen_row(unsigned row, char out[33]);
/* PIZERO-191: where FDC_TRACE prints. Serial (USB) on a board; the
 * pizero_fdctrace_uart env sets Serial1 (UART0, GPIO 0/1), which is the
 * port the cocozero emulator shows. */
#if defined(FDC_TRACE) && !defined(FDC_TRACE_PORT)
#define FDC_TRACE_PORT Serial
#endif
void coco_machine_palette_set_default(const uint16_t *rgb565, uint16_t mask);

/* PIZERO-81d: restart as if powered on (RAM zeroed so BASIC cold-starts,
 * SAM reset), keeping the installed cartridge, disk reader and drives. */
void coco_machine_cold_reset(void);

/* PIZERO-349: commands of our own in BASIC, the ROMs unchanged (basic_words.h;
 * CPU_TRAPS builds only, otherwise this does nothing). Its functions are called
 * part way through a frame, so they must be quick and must not reset the
 * machine. NULL turns the commands off. k must stay valid. */
struct basic_commands;
void coco_machine_set_commands(const struct basic_commands *k);
void coco_machine_want_keys(_Bool on);           /* PIZERO-370: call their poll */

/* Floppy disk callback. drive/track/sector identify the requested sector.
 * Write 256 bytes into `out256`. Return 0 on success, COCO_DISK_NOT_READY
 * for an empty drive, or any other non-zero value for an error (record not
 * found). Sector numbers are 1-based per WD2797 convention. */
#define COCO_DISK_NOT_READY 2
typedef int (*coco_disk_read_sector_fn)(unsigned drive, unsigned track,
                                        unsigned sector, uint8_t *out256);

/* Install (or remove with NULL) the disk-read callback used by the
 * cartridge-side FDC at $FF48-$FF4B. */
void coco_machine_install_disk_reader(coco_disk_read_sector_fn fn);

/* PIZERO-66: sector write. Called once with in256 == NULL when a Write
 * Sector command arrives (the WD2797 samples write-protect at command
 * start): return 0 if the drive will take a write, else the error. Called
 * again with the 256 bytes once the CPU has written them all. Return 0 on
 * success, COCO_DISK_NOT_READY, COCO_DISK_WRITE_PROTECT, or another non-zero
 * value for a write fault. Without a writer every disk is write-protected. */
#define COCO_DISK_WRITE_PROTECT 3
typedef int (*coco_disk_write_sector_fn)(unsigned drive, unsigned track,
                                         unsigned sector, const uint8_t *in256);
void coco_machine_install_disk_writer(coco_disk_write_sector_fn fn);

/* PIZERO-66: called when the $FF40 latch turns the drive motor off (bit 3
 * 1 -> 0), which Disk BASIC and NitrOS-9 do a couple of seconds after the
 * last access. The host flushes pending writes to the card here. */
typedef void (*coco_disk_idle_fn)(void);
void coco_machine_install_disk_idle(coco_disk_idle_fn fn);

/* PIZERO-114: the drive DECB last selected at $FF40 (0-3), so the F12
 * overlay can open on the drive the program was using. */
unsigned coco_machine_fdc_drive(void);

/* Directly write `len` bytes from `src` into emulator RAM starting at
 * `addr`. Bypasses the 6809 / SAM / TY logic, used by AMOLED-26 to
 * direct-load LOADM .bin segments without going through DECB. Wraps
 * around at 64 KB. */
void coco_machine_loadm_write(uint16_t addr, const uint8_t *src, uint16_t len);

/* Set the 6809's PC register to `entry`. Used after coco_machine_loadm_write
 * to simulate an EXEC. Be careful: the CPU might be mid-instruction; this
 * is intended to be called only when the machine is paused. */
void coco_machine_jump(uint16_t entry);


/* Run the CPU for approximately cycles 6809 cycles (1 cycle = 16
 * 14.31818 MHz ticks on slow cycle, less on fast). The VDG event
 * queue is pumped as a side-effect of CPU memory cycles. */
void coco_machine_run_cycles(uint32_t cycles);

#ifdef CPU_PROF
// PIZERO-209: copy and clear the profile counters (cpu_prof.h). The first
// call enables the M33 cycle counter and measures what one timing window
// costs: 'window_in' inside a bus window, 'window_full' in the run overall.
struct cpu_prof;
void coco_machine_cpu_prof(struct cpu_prof *out, uint32_t *window_in, uint32_t *window_full);
#endif

/* Audio (PIZERO-18). As the machine runs, the CoCo 6-bit DAC + single-bit
 * sound are sampled at coco_machine_audio_rate() Hz (mono, signed 16-bit)
 * into an internal ring. Drain up to `max` samples into `dst`; returns the
 * number read (0 if none pending). Samples are overwritten oldest-first if a
 * sink falls behind, so a slow/absent consumer never blocks emulation. */
size_t coco_machine_audio_read(int16_t *dst, size_t max);
/* PIZERO-250: the samples as left and right pairs, 2 * max values into lr.
 * They differ only for the Symphony-12 in stereo; mono is their average. */
size_t coco_machine_audio_read_lr(int16_t *lr, size_t max);
uint32_t coco_machine_audio_rate(void);
/* PIZERO-121: the rate the servo is currently asking the producer for. Differs
 * from the nominal rate by a few parts per million to hold the ring near half
 * full against the pixel clock it cannot agree with. */
uint32_t coco_machine_audio_rate_now(void);
/* Diagnostic (PIZERO-38/39): current ring fill (samples) + cumulative
 * overflow-skip count, for tuning the streaming data-island audio producer/consumer. */
void coco_machine_audio_stats(uint32_t *fill, uint32_t *skips);
/* Diagnostic (PIZERO-118): cumulative samples the source has emitted, and how
 * many of those were audible (away from the DAC's resting level). With the
 * consumer's underrun count these tell "nothing to play" apart from "failed to
 * deliver"; the underrun count alone cannot. */
void coco_machine_audio_counters(uint32_t *produced, uint32_t *tone);

/* Current VDG mode as raw PIA1-B bits: bit 7 graphics/alpha, bits 6-4 GM,
 * bit 3 CSS (PIZERO-119). Render cost differs by an order of magnitude
 * between the alpha, RG6 and general-graphics paths, so a render time is
 * only meaningful alongside this. */
uint8_t coco_machine_vdg_mode_bits(void);
uint8_t coco_machine_sam_v(void);   /* PIZERO-140: SAM VDG address mode, 0-7 */

/* Pointer to the current VDG buffer: COCO_VDG_W * COCO_VDG_H bytes,
 * one palette index per pixel. Stable for the lifetime of the
 * machine; callers should not free or modify it. */
const uint8_t *coco_machine_get_vdg_buffer(void);

/* AMOLED-57 phase 2: regenerate vdg_buffer from current CoCo state
 * (PIA1 PB mode bits + SAM F register + RAM). Called from core 1
 * each frame in place of core 0's render_scanline, which we suppress
 * via SUPPRESS_RENDER_SCANLINE in this build. */
void coco_machine_render_frame(void);

/* PIZERO-133: CoCo 3 mode, chosen by passing coco_machine_init a 32 KB
 * Super Extended Color BASIC ROM. The GIME then draws each scanline straight
 * into the framebuffer given here, so render_frame and the VDG blit are not
 * used: 320x240 RGB565, or with VIDEO_640 640x240 bytes of GIME colour
 * (PIZERO-134). */
void coco_machine_set_framebuffer(void *fb);
_Bool coco_machine_is_coco3(void);
/* PIZERO-213: the CoCo 3 only rewrites rows whose pixels changed; call this
 * after drawing anything else into the framebuffer so every row is redrawn. */
void coco_machine_video_invalidate(void);
// PIZERO-330: core 1's share of the CoCo 3's line decode: one line if one is
// waiting. True when it did one. Called between TMDS lines.
bool coco_machine_core1_work(void);

/* Diagnostic accessors: useful for smoke tests. */
uint16_t coco_machine_get_pc(void);
uint32_t coco_machine_get_total_mem_cycles(void);
uint32_t coco_machine_get_render_lines(void);
const uint8_t *coco_machine_peek_ram(uint16_t addr);   /* as BASIC maps it at power-on */

/* Keyboard injection: press/release simulated keys by DSCAN_* code
 * (see lib/xroar_core/src/dkbd.h). The PIA0 port A pre-read hook resolves
 * the active row(s) from PIA0 port B at read time and pulls down the
 * matching column bits. All keys released initially. */
void coco_machine_press_key(uint8_t dscan);
void coco_machine_release_key(uint8_t dscan);
void coco_machine_release_all_keys(void);

/* PIZERO-163: who is pressing. Each source has its own layer of the key
 * matrix, and a key is down while any source holds it, so the serial typer
 * or a gamepad button cannot drop a key the USB keyboard is holding. The
 * three calls above act on the USB keyboard's layer, except release_all,
 * which clears every layer. */
enum { COCO_KEYS_USB = 0, COCO_KEYS_TYPED = 1, COCO_KEYS_PAD = 2, COCO_KEY_SOURCES = 3 };
void coco_machine_press_key_src(int src, uint8_t dscan);
void coco_machine_release_key_src(int src, uint8_t dscan);
void coco_machine_release_all_keys_src(int src);

/* PIZERO-13: joysticks. Port 0 = RIGHT (fire on PIA0 PA0), port 1 = LEFT
 * (PA1); axis 0 = X (0 left, 65535 right), axis 1 = Y (0 up, 65535 down).
 * Center is 32767; all start centered with fire released. */
void coco_machine_set_joystick_axis(int port, int axis, uint16_t value);
void coco_machine_set_joystick_fire(int port, _Bool pressed);
/* PIZERO-215: a CoCo 3 joystick's second button (PA2 right, PA3 left);
 * ignored on a CoCo 2, where those lines are only keyboard rows. */
void coco_machine_set_joystick_fire2(int port, _Bool pressed);
void coco_machine_release_all_joysticks(void);

/* PIZERO-55/85: the 16-entry palette register file the blit reads per pixel.
 * Writable, so a guest's writes to the GIME registers at $FFB0-$FFBF recolour
 * the machine live (build with -DGIME_PALETTE), and so the BIOS editor can
 * later drive the same table. Defaults to the stock VDG colours, so an
 * untouched machine looks exactly as it did before. */
const uint16_t *coco_machine_palette(void);
void coco_machine_palette_reset(void);
void coco_machine_palette_set(uint8_t idx, uint16_t rgb565);
uint16_t coco_machine_palette_get(uint8_t idx);
_Bool coco_machine_palette_written(void);

#ifdef __cplusplus
}
#endif

#endif
