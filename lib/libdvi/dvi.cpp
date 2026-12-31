#include <stdlib.h>
#include "hardware/dma.h"
#include "hardware/irq.h"

#include "dvi.h"
#include "dvi_timing.h"
#include "dvi_serialiser.h"
#include "tmds_encode.h"

// Time-critical functions pulled into RAM but each in a unique section to
// allow garbage collection
#define __dvi_func(f) __not_in_flash_func(f)
#define __dvi_func_x(f) __scratch_x(__STRING(f)) f

// PIZERO-175: encode 16bpp scanlines on the RP2350's SIO hardware TMDS
// encoder instead of the software tables. Read once per scanline, so it can
// change while the display runs; the next line uses the new encoder.
volatile bool dvi_sio_tmds_encode = false;

// We require exclusive use of a DMA IRQ line. (you wouldn't want to share
// anyway). It's possible in theory to hook both IRQs and have two DVI outs.
static struct dvi_inst *dma_irq_privdata[2];
static void dvi_dma0_irq();
static void dvi_dma1_irq();

void dvi_init(struct dvi_inst *inst, uint spinlock_tmds_queue, uint spinlock_colour_queue) {
	dvi_timing_state_init(&inst->timing_state);
	dvi_serialiser_init(&inst->ser_cfg);
	for (int i = 0; i < N_TMDS_LANES; ++i) {
		inst->dma_cfg[i].chan_ctrl = dma_claim_unused_channel(true);
		inst->dma_cfg[i].chan_data = dma_claim_unused_channel(true);
		inst->dma_cfg[i].tx_fifo = (void*)&inst->ser_cfg.pio->txf[inst->ser_cfg.sm_tmds[i]];
		inst->dma_cfg[i].dreq = pio_get_dreq(inst->ser_cfg.pio, inst->ser_cfg.sm_tmds[i], true);
	}
	inst->late_scanline_ctr = 0;
	inst->tmds_buf_release_next = NULL;
	inst->tmds_buf_release = NULL;
	queue_init_with_spinlock(&inst->q_tmds_valid,   sizeof(void*),  8, spinlock_tmds_queue);
	queue_init_with_spinlock(&inst->q_tmds_free,    sizeof(void*),  8, spinlock_tmds_queue);
	queue_init_with_spinlock(&inst->q_colour_valid, sizeof(void*),  8, spinlock_colour_queue);
	queue_init_with_spinlock(&inst->q_colour_free,  sizeof(void*),  8, spinlock_colour_queue);

	dvi_setup_scanline_for_vblank(inst->timing, inst->dma_cfg, true, &inst->dma_list_vblank_sync);
	dvi_setup_scanline_for_vblank(inst->timing, inst->dma_cfg, false, &inst->dma_list_vblank_nosync);
	dvi_setup_scanline_for_active(inst->timing, inst->dma_cfg, (uint32_t*)SRAM_BASE, &inst->dma_list_active);

	for (int i = 0; i < DVI_N_TMDS_BUFFERS; ++i) {
		void *tmdsbuf;
#if DVI_MONOCHROME_TMDS
		tmdsbuf = malloc(inst->timing->h_active_pixels / DVI_SYMBOLS_PER_WORD * sizeof(uint32_t));
#else
		tmdsbuf = malloc(3 * inst->timing->h_active_pixels / DVI_SYMBOLS_PER_WORD * sizeof(uint32_t));
#endif
		if (!tmdsbuf)
			panic("TMDS buffer allocation failed");
		queue_add_blocking_u32(&inst->q_tmds_free, &tmdsbuf);
	}
}

// The IRQs will run on whichever core calls this function (this is why it's
// called separately from dvi_init)
void dvi_register_irqs_this_core(struct dvi_inst *inst, uint irq_num) {
	uint32_t mask_sync_channel = 1u << inst->dma_cfg[TMDS_SYNC_LANE].chan_data;
	uint32_t mask_all_channels = 0;
	for (int i = 0; i < N_TMDS_LANES; ++i)
		mask_all_channels |= 1u << inst->dma_cfg[i].chan_ctrl | 1u << inst->dma_cfg[i].chan_data;

	dma_hw->ints0 = mask_sync_channel;
	if (irq_num == DMA_IRQ_0) {
		hw_write_masked(&dma_hw->inte0, mask_sync_channel, mask_all_channels);
		dma_irq_privdata[0] = inst;
		irq_set_exclusive_handler(DMA_IRQ_0, dvi_dma0_irq);
	}
	else {
		hw_write_masked(&dma_hw->inte1, mask_sync_channel, mask_all_channels);
		dma_irq_privdata[1] = inst;
		irq_set_exclusive_handler(DMA_IRQ_1, dvi_dma1_irq);
	}
	irq_set_enabled(irq_num, true);
}

// Set up control channels to make transfers to data channels' control
// registers (but don't trigger the control channels -- this is done either by
// data channel CHAIN_TO or an initial write to MULTI_CHAN_TRIGGER)
static inline void __attribute__((always_inline)) _dvi_load_dma_op(const struct dvi_lane_dma_cfg dma_cfg[], struct dvi_scanline_dma_list *l) {
	for (int i = 0; i < N_TMDS_LANES; ++i) {
		dma_channel_config cfg = dma_channel_get_default_config(dma_cfg[i].chan_ctrl);
		channel_config_set_ring(&cfg, true, 4); // 16-byte write wrap
		channel_config_set_read_increment(&cfg, true);
		channel_config_set_write_increment(&cfg, true);
		dma_channel_configure(
			dma_cfg[i].chan_ctrl,
			&cfg,
			&dma_hw->ch[dma_cfg[i].chan_data],
			dvi_lane_from_list(l, i),
			4, // Configure all 4 registers then halt until next CHAIN_TO
			false
		);
	}
}

// Setup first set of control block lists, configure the control channels, and
// trigger them. Control channels will subsequently be triggered only by DMA
// CHAIN_TO on data channel completion. IRQ handler *must* be prepared before
// calling this. (Hooked to DMA IRQ0)
void dvi_start(struct dvi_inst *inst) {
	_dvi_load_dma_op(inst->dma_cfg, &inst->dma_list_vblank_nosync);
	dma_start_channel_mask(
		(1u << inst->dma_cfg[0].chan_ctrl) |
		(1u << inst->dma_cfg[1].chan_ctrl) |
		(1u << inst->dma_cfg[2].chan_ctrl));

	// We really don't want the FIFOs to bottom out, so wait for full before
	// starting the shift-out.
	for (int i = 0; i < N_TMDS_LANES; ++i)
		while (!pio_sm_is_tx_fifo_full(inst->ser_cfg.pio, inst->ser_cfg.sm_tmds[i]))
			tight_loop_contents();
	dvi_serialiser_enable(&inst->ser_cfg, true);
}

static inline void __dvi_func_x(_dvi_prepare_scanline_8bpp)(struct dvi_inst *inst, uint32_t *scanbuf) {
	uint32_t *tmdsbuf;
	queue_remove_blocking_u32(&inst->q_tmds_free, &tmdsbuf);
	uint pixwidth = inst->timing->h_active_pixels;
	uint words_per_channel = pixwidth / DVI_SYMBOLS_PER_WORD;
	// Scanline buffers are half-resolution; the functions take the number of *input* pixels as parameter.
	tmds_encode_data_channel_8bpp(scanbuf, tmdsbuf + 0 * words_per_channel, pixwidth / 2, DVI_8BPP_BLUE_MSB,  DVI_8BPP_BLUE_LSB );
	tmds_encode_data_channel_8bpp(scanbuf, tmdsbuf + 1 * words_per_channel, pixwidth / 2, DVI_8BPP_GREEN_MSB, DVI_8BPP_GREEN_LSB);
	tmds_encode_data_channel_8bpp(scanbuf, tmdsbuf + 2 * words_per_channel, pixwidth / 2, DVI_8BPP_RED_MSB,   DVI_8BPP_RED_LSB  );
	queue_add_blocking_u32(&inst->q_tmds_valid, &tmdsbuf);
}

static inline void __dvi_func_x(_dvi_prepare_scanline_16bpp)(struct dvi_inst *inst, uint32_t *scanbuf) {
	uint32_t *tmdsbuf;
	queue_remove_blocking_u32(&inst->q_tmds_free, &tmdsbuf);
	uint pixwidth = inst->timing->h_active_pixels;
	uint words_per_channel = pixwidth / DVI_SYMBOLS_PER_WORD;
#if !PICO_RP2040
	if (dvi_sio_tmds_encode)
		tmds_encode_16bpp_sio_doubled(scanbuf, tmdsbuf, pixwidth / 2, words_per_channel);
	else
#endif
	{
	tmds_encode_data_channel_16bpp(scanbuf, tmdsbuf + 0 * words_per_channel, pixwidth / 2, DVI_16BPP_BLUE_MSB,  DVI_16BPP_BLUE_LSB );
	tmds_encode_data_channel_16bpp(scanbuf, tmdsbuf + 1 * words_per_channel, pixwidth / 2, DVI_16BPP_GREEN_MSB, DVI_16BPP_GREEN_LSB);
	tmds_encode_data_channel_16bpp(scanbuf, tmdsbuf + 2 * words_per_channel, pixwidth / 2, DVI_16BPP_RED_MSB,   DVI_16BPP_RED_LSB  );
	}
	queue_add_blocking_u32(&inst->q_tmds_valid, &tmdsbuf);
}

// "Worker threads" for TMDS encoding (core enters and never returns, but still handles IRQs)

// Version where each record in q_colour_valid is one scanline:
void __dvi_func(dvi_scanbuf_main_8bpp)(struct dvi_inst *inst) {
	uint y = 0;
	while (1) {
		uint32_t *scanbuf;
		queue_remove_blocking_u32(&inst->q_colour_valid, &scanbuf);
		_dvi_prepare_scanline_8bpp(inst, scanbuf);
		queue_add_blocking_u32(&inst->q_colour_free, &scanbuf);
		++y;
		if (y == inst->timing->v_active_lines) {
			y = 0;
		}
	}
	__builtin_unreachable();
}

// Ugh copy/paste but it lets us garbage collect the TMDS stuff that is not being used from .scratch_x
void __dvi_func(dvi_scanbuf_main_16bpp)(struct dvi_inst *inst) {
	uint y = 0;
	while (1) {
		uint32_t *scanbuf;
		queue_remove_blocking_u32(&inst->q_colour_valid, &scanbuf);
		_dvi_prepare_scanline_16bpp(inst, scanbuf);
		queue_add_blocking_u32(&inst->q_colour_free, &scanbuf);
		++y;
		if (y == inst->timing->v_active_lines) {
			y = 0;
		}
	}
	__builtin_unreachable();
}

// PIZERO addition: static-framebuffer worker. Unlike dvi_scanbuf_main_16bpp,
// this does NOT pop scanlines from q_colour_valid -- it reads a fixed RGB565
// framebuffer (row stride = timing h_active/DVI_SYMBOLS_PER_WORD, i.e. 320 for
// the 640x480 doubled mode) directly and re-encodes it forever. This decouples
// the display (paced to the refresh by q_tmds_free) from the producer: the
// other core can rewrite the framebuffer at any rate without ever starving the
// encoder. A slow producer just yields tearing, never solid-red dropouts.
void __dvi_func(dvi_static_framebuf_main_16bpp)(struct dvi_inst *inst, const uint16_t * volatile *framebuf_ptr) {
	const uint h = inst->timing->v_active_lines / DVI_VERTICAL_REPEAT;
	const uint stride = inst->timing->h_active_pixels / DVI_SYMBOLS_PER_WORD;
	while (1) {
		// Sample the front buffer once per frame so the producer can swap it
		// at a frame boundary -> tear-free double buffering.
		const uint16_t *framebuf = *framebuf_ptr;
		for (uint y = 0; y < h; ++y)
			_dvi_prepare_scanline_16bpp(inst, (uint32_t *)(framebuf + y * stride));
	}
	__builtin_unreachable();
}

#if !PICO_RP2040
// PIZERO-134: as above, from one-byte palette indices at full resolution, on
// the SIO hardware encoder.
#ifdef CPU_PROF
// PIZERO-330 (this project): microseconds core 1 spent waiting for a free
// TMDS buffer, its spare time, and lines encoded; read and cleared by core 0.
#include "hardware/timer.h"
volatile uint32_t g_dvi_c1_wait_us, g_dvi_c1_lines;
#endif

// PIZERO-330 (this project): work core 1 does while it waits for a free TMDS
// buffer, so it never delays a line whose buffer is free: the CoCo 3's line
// decode. Returns true when it did something (and is asked again), false
// to sleep until the next event as before. NULL: none.
bool (*volatile dvi_idle_work)(void);

static inline void __dvi_func(dvi_take_free)(struct dvi_inst *inst, uint32_t **tmdsbuf) {
	while (!queue_try_remove_u32(&inst->q_tmds_free, tmdsbuf)) {
		bool (*work)(void) = dvi_idle_work;
		if (!work || !work())
			__wfe();
	}
}

void __dvi_func(dvi_static_framebuf_main_pal8)(struct dvi_inst *inst, const uint8_t * volatile *framebuf_ptr, const uint16_t *palette) {
	const uint h = inst->timing->v_active_lines / DVI_VERTICAL_REPEAT;
	const uint w = inst->timing->h_active_pixels;
	const uint words_per_channel = w / DVI_SYMBOLS_PER_WORD;
	while (1) {
		const uint8_t *framebuf = *framebuf_ptr;
		for (uint y = 0; y < h; ++y) {
			uint32_t *tmdsbuf;
#ifdef CPU_PROF
			uint32_t w0 = timer_hw->timerawl;
			dvi_take_free(inst, &tmdsbuf);
			g_dvi_c1_wait_us += timer_hw->timerawl - w0;
			g_dvi_c1_lines++;
#else
			dvi_take_free(inst, &tmdsbuf);
#endif
			tmds_encode_pal8_sio(framebuf + y * w, palette, tmdsbuf, w, words_per_channel);
			queue_add_blocking_u32(&inst->q_tmds_valid, &tmdsbuf);
		}
	}
	__builtin_unreachable();
}
#endif

extern volatile uint32_t g_dvi_nodata;

static void __dvi_func(dvi_dma_irq_handler)(struct dvi_inst *inst) {
	// Every fourth interrupt marks the start of the horizontal active region. We
	// now have until the end of this region to generate DMA blocklist for next
	// scanline.
	dvi_timing_state_advance(inst->timing, &inst->timing_state);
	if (inst->tmds_buf_release && !queue_try_add_u32(&inst->q_tmds_free, &inst->tmds_buf_release))
		panic("TMDS free queue full in IRQ!");
	inst->tmds_buf_release = inst->tmds_buf_release_next;
	inst->tmds_buf_release_next = NULL;

	// Make sure all three channels have definitely loaded their last block
	// (should be within a few cycles of one another)
	for (int i = 0; i < N_TMDS_LANES; ++i) {
		while (dma_debug_hw->ch[inst->dma_cfg[i].chan_data].dbg_tcr != inst->timing->h_active_pixels / DVI_SYMBOLS_PER_WORD)
			tight_loop_contents();
	}

	uint32_t *tmdsbuf;
	while (inst->late_scanline_ctr > 0 && queue_try_remove_u32(&inst->q_tmds_valid, &tmdsbuf)) {
		// If we displayed this buffer then it would be in the wrong vertical
		// position on-screen. Just pass it back.
		queue_add_blocking_u32(&inst->q_tmds_free, &tmdsbuf);
		--inst->late_scanline_ctr;
	}

	if (inst->timing_state.v_state != DVI_STATE_ACTIVE) {
		// Don't care
		tmdsbuf = NULL;
	}
	else if (queue_try_peek_u32(&inst->q_tmds_valid, &tmdsbuf)) {
		if (inst->timing_state.v_ctr % DVI_VERTICAL_REPEAT == DVI_VERTICAL_REPEAT - 1) {
			queue_remove_blocking_u32(&inst->q_tmds_valid, &tmdsbuf);
			inst->tmds_buf_release_next = tmdsbuf;
		}
	}
	else {
		// No valid scanline was ready: the last one is sent again (below)
		tmdsbuf = NULL;
		g_dvi_nodata = g_dvi_nodata + 1;
		if (inst->timing_state.v_ctr % DVI_VERTICAL_REPEAT == DVI_VERTICAL_REPEAT - 1)
			++inst->late_scanline_ctr;
	}

	switch (inst->timing_state.v_state) {
		case DVI_STATE_ACTIVE:
			// PIZERO-30: per-line audio-island repoint (or static framing) before load.
			if (inst->active_line_callback)
				inst->active_line_callback();
			// PIZERO-407: with no line ready, the list still holds the last one's.
			// Upstream sends a solid red line from a list of its own, but that
			// has none of the HDMI framing ours is given in main.cpp (preamble,
			// guard band), and a sink can lose the signal over one such line.
			if (tmdsbuf)
				dvi_update_scanline_data_dma(inst->timing, tmdsbuf, &inst->dma_list_active);
			_dvi_load_dma_op(inst->dma_cfg, &inst->dma_list_active);
			if (inst->scanline_callback && inst->timing_state.v_ctr % DVI_VERTICAL_REPEAT == DVI_VERTICAL_REPEAT - 1) {
				inst->scanline_callback();
			}
			break;
		case DVI_STATE_SYNC:
			_dvi_load_dma_op(inst->dma_cfg, &inst->dma_list_vblank_sync);
			break;
		default:
			// PIZERO-30: per-vblank-line hook -- repoints the data-island
			// read_addrs before this line's DMA list is loaded. Must be cheap
			// (a few pointer stores -- NO encoding in the IRQ; see Option A).
			if (inst->vblank_callback)
				inst->vblank_callback();
			_dvi_load_dma_op(inst->dma_cfg, &inst->dma_list_vblank_nosync);
			break;
	}
}

// PIZERO-407: how the line interrupt keeps up, for the [video] log line. It has
// from one line's start to the end of its picture (about 25 us of the 31.8) to
// queue the next one; past that the screen gets a bad line, or loses sync.
volatile uint32_t g_dvi_irq_us, g_dvi_gap_us;       // the longest run, and the longest wait from one to the next
volatile uint32_t g_dvi_late, g_dvi_nodata;         // since boot: lines queued too late, lines with no picture ready

static inline void __dvi_func(dvi_irq_timed)(struct dvi_inst *inst) {
	static uint32_t last;
	uint32_t t0 = timer_hw->timerawl;
	dvi_dma_irq_handler(inst);
	uint32_t us = timer_hw->timerawl - t0, gap = last ? t0 - last : 0;
	last = t0;
	if (us > g_dvi_irq_us) g_dvi_irq_us = us;
	if (gap > g_dvi_gap_us) g_dvi_gap_us = gap;
	if (gap + us > 56) g_dvi_late = g_dvi_late + 1;
}

static void __dvi_func(dvi_dma0_irq)() {
	struct dvi_inst *inst = dma_irq_privdata[0];
	dma_hw->ints0 = 1u << inst->dma_cfg[TMDS_SYNC_LANE].chan_data;
	dvi_irq_timed(inst);
}

static void __dvi_func(dvi_dma1_irq)() {
	struct dvi_inst *inst = dma_irq_privdata[1];
	dma_hw->ints1 = 1u << inst->dma_cfg[TMDS_SYNC_LANE].chan_data;
	dvi_irq_timed(inst);
}
