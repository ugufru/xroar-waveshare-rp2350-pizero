// SPDX-License-Identifier: MIT
// HDMI data-island packet encoder — see dvi_data_island.h.
// Ported from shuichitakano/pico_lib dvi/data_packet.cpp (MIT, © Shuichi Takano;
// same library lineage as our vendored libdvi). See LICENSE / PROVENANCE.md in
// this directory. BCH table generated from the HDMI ECC polynomial.

#include "dvi_data_island.h"
#include <string.h>

// PIZERO-37: the per-scanline audio encode (dvi_di_encode_*, set_audio_samples,
// compute_parity) and its TERC4 table must run from RAM, not XIP flash, so they
// can be called in the core-1 DMA IRQ without an XIP stall (the suspected cause
// of the original "Option A" screen blackout). We place them in `.time_critical`
// (the same RAM section pico-sdk's __not_in_flash uses, and which libdvi's other
// hot functions already land in) via an explicit attribute -- not relying on a
// pico header, so this C file still builds standalone for the host test. On a
// host build (DVI_DI_HOST_TEST) the attribute is a no-op.
#ifdef DVI_DI_HOST_TEST
#define DVI_DI_RAMFUNC
#define DVI_DI_RAMDATA
#else
#define DVI_DI_RAMFUNC __attribute__((section(".time_critical.dvi_di")))
#define DVI_DI_RAMDATA __attribute__((section(".time_critical.dvi_di_rodata")))
#endif

// TERC4: 4-bit -> 10-bit symbols (HDMI 1.4 spec / reference, verbatim).
// RAM-resident (PIZERO-37): read by dvi_di_terc4x2() inside the IRQ-side encode.
const uint16_t DVI_DI_RAMDATA dvi_terc4_syms[16] = {
	0x29c, 0x263, 0x2e4, 0x2e2,   // 0b1010011100 0b1001100011 0b1011100100 0b1011100010
	0x171, 0x11e, 0x18e, 0x13c,   // 0b0101110001 0b0100011110 0b0110001110 0b0100111100
	0x2cc, 0x139, 0x19c, 0x2c6,   // 0b1011001100 0b0100111001 0b0110011100 0b1011000110
	0x28e, 0x271, 0x163, 0x2c3,   // 0b1010001110 0b1001110001 0b0101100011 0b1011000011
};

// BCH-8 parity table: LSB-first, polynomial 0x83 (the HDMI ECC generator
// x^8+x^7+x^6+x^4+x^2+1). Verified to reproduce the reference table's known
// bytes (0x00,0xd9,0xb5,0x6c,...). Generated once by dvi_di_init().
static uint8_t bch_table[256];
static bool    bch_ready = false;

void dvi_di_init(void) {
	for (int n = 0; n < 256; ++n) {
		int c = n;
		for (int i = 0; i < 8; ++i)
			c = (c & 1) ? ((c >> 1) ^ 0x83) : (c >> 1);
		bch_table[n] = (uint8_t)c;
	}
	bch_ready = true;
}

static uint8_t DVI_DI_RAMFUNC bch(const uint8_t *p, int n) {
	uint8_t v = 0;
	for (int i = 0; i < n; ++i)
		v = bch_table[p[i] ^ v];
	return v;
}

void DVI_DI_RAMFUNC dvi_di_compute_parity(dvi_data_packet_t *pkt) {
	pkt->header[3] = bch(pkt->header, 3);
	for (int i = 0; i < 4; ++i)
		pkt->subpacket[i][7] = bch(pkt->subpacket[i], 7);
}

void dvi_di_set_null(dvi_data_packet_t *pkt) {
	memset(pkt, 0, sizeof(*pkt));   // Null packet: type 0, all zero.
}

// HDMI Audio Clock Regeneration: header type 1; each of the 4 subpackets carries
// the same 20-bit CTS and N values (SB0 reserved=0).
void dvi_di_set_acr(dvi_data_packet_t *pkt, uint32_t cts, uint32_t n) {
	memset(pkt, 0, sizeof(*pkt));
	pkt->header[0] = 0x01;
	for (int i = 0; i < 4; ++i) {
		pkt->subpacket[i][0] = 0;
		pkt->subpacket[i][1] = (uint8_t)(cts >> 16) & 0x0f;
		pkt->subpacket[i][2] = (uint8_t)(cts >> 8);
		pkt->subpacket[i][3] = (uint8_t)(cts);
		pkt->subpacket[i][4] = (uint8_t)(n >> 16) & 0x0f;
		pkt->subpacket[i][5] = (uint8_t)(n >> 8);
		pkt->subpacket[i][6] = (uint8_t)(n);
	}
}

// Lay an InfoFrame (type/version/length header + payload bytes PB1..PBlen) into
// a packet, computing the CEA checksum into PB0. Payload occupies the four
// subpackets, 7 bytes each: PB0..6 -> sp[0], PB7..13 -> sp[1], etc.
static void set_infoframe(dvi_data_packet_t *pkt, uint8_t type, uint8_t ver,
                          uint8_t len, const uint8_t *pb /* pb[1..len] */) {
	memset(pkt, 0, sizeof(*pkt));
	pkt->header[0] = type;
	pkt->header[1] = ver;
	pkt->header[2] = len;
	uint8_t sum = type + ver + len;
	for (int k = 1; k <= len; ++k) sum += pb[k];
	uint8_t pb0 = (uint8_t)(0x100 - sum);   // checksum so total & 0xff == 0
	// Scatter PB0..PBlen across the subpackets (7 bytes each).
	for (int k = 0; k <= len; ++k) {
		uint8_t v = (k == 0) ? pb0 : pb[k];
		pkt->subpacket[k / 7][k % 7] = v;
	}
}

// Minimal AVI InfoFrame (type 0x82, v2, len 13). RGB, no special colorimetry.
void dvi_di_set_avi_infoframe(dvi_data_packet_t *pkt, uint8_t vic) {
	uint8_t pb[14] = {0};
	pb[1] = 0x00;   // Y=0 (RGB), no active-format info
	pb[2] = 0x08;   // R=8 (active portion = no data), no aspect override
	pb[3] = 0x00;
	pb[4] = vic;    // Video Identification Code (0 = unknown / not a CEA mode)
	pb[5] = 0x00;   // pixel repetition = none
	set_infoframe(pkt, 0x82, 2, 13, pb);
}

// Audio InfoFrame (type 0x84, v1, len 10). channels = count-1 (0 => 2ch refer).
void dvi_di_set_audio_infoframe(dvi_data_packet_t *pkt, uint8_t channels,
                                uint8_t sf_code, uint8_t ss_code) {
	uint8_t pb[11] = {0};
	pb[1] = (uint8_t)(channels & 0x07);                 // CC (CT=0: refer to stream)
	pb[2] = (uint8_t)(((sf_code & 0x07) << 2) | (ss_code & 0x03));
	pb[3] = 0x00;                                       // format
	pb[4] = 0x00;                                       // CA: channel allocation
	pb[5] = 0x00;                                       // LFE/level shift/downmix
	set_infoframe(pkt, 0x84, 1, 10, pb);
}

// General Control Packet (type 0x03): AV-mute control + color-depth (24-bit).
void dvi_di_set_gcp(dvi_data_packet_t *pkt, bool set_avmute) {
	memset(pkt, 0, sizeof(*pkt));
	pkt->header[0] = 0x03;
	pkt->subpacket[0][0] = set_avmute ? 0x01 : 0x10;    // SET_AVMUTE / CLR_AVMUTE
	pkt->subpacket[0][1] = 0x00;                        // CD=0 (24-bit), PP=0
}

// Audio Sample Packet (type 0x02). nframes (1..4) IEC 60958 stereo frames.
// header[1] = layout 0 (2 channels) and sample_present, one bit per subpacket;
// header[2] bits 4-7 = B.0-B.3, set on the subpacket whose frame starts a
// 192-frame IEC block. 16-bit samples go in bytes [1..2] (left) and [4..5]
// (right) of each subpacket, the top of the 24-bit IEC word; byte 6 is
// V U C P for left (bits 0-3) and right (bits 4-7), P even parity over the
// sample and V U C.
//
// PIZERO-223: this was FRANK's packet (rh1tech/FRANK, shuichitakano): V=1 on
// every sample (IEC: "not reliable"), no channel status (all zero, which reads
// as 44.1 kHz against the 48 kHz in ACR and the Audio InfoFrame), and B set
// only when a packet began exactly on frame 0, so a block start falling on a
// packet's second to fourth frame was skipped. SN76489 chords came out mushy
// on two TVs while the same samples were clean before the link. Now V=0, a
// consumer channel status declaring linear PCM, 48 kHz and 16 bits is sent,
// and B marks every block start.
static inline int iec_par(unsigned b) { b ^= b >> 4; b ^= b >> 2; b ^= b >> 1; return b & 1; }

// IEC 60958-3 consumer channel status, bit n = byte n/8, bit n%8 (sent bit 0
// first, one bit per frame). Byte 0: consumer, linear PCM, copying permitted
// (bit 2), no pre-emphasis. Byte 2: channel number, filled per subframe.
// Byte 3: 48 kHz (bit 25). Byte 4: 16-bit words, max 20 (bit 33).
// Read from core 1's scanline IRQ, which must not touch flash (PIZERO-37), so
// placed in RAM by name: leaving off the const is not enough, as the compiler
// sees that nothing writes it and puts it in flash (PIZERO-407).
static const uint8_t DVI_DI_RAMDATA iec_cs[24] = { 0x04, 0x00, 0x00, 0x02, 0x02 };

static inline unsigned iec_cs_bit(unsigned frame, unsigned chan) {
	unsigned byte = frame >> 3, bit = frame & 7;
	unsigned v = iec_cs[byte];
	if (byte == 2) v |= chan << 4;                       // bits 20-23: 1 left, 2 right
	return (v >> bit) & 1u;
}

void DVI_DI_RAMFUNC dvi_di_set_audio_samples(dvi_data_packet_t *pkt, const int16_t *lr,
                              int nframes, uint32_t frame_ctr) {
	// Not memset, which is in flash (PIZERO-407); volatile, or the compiler
	// makes this loop a call to it.
	volatile uint8_t *z = (volatile uint8_t *)pkt;
	for (unsigned i = 0; i < sizeof(*pkt); ++i) z[i] = 0;
	if (nframes < 1) nframes = 1;
	if (nframes > 4) nframes = 4;
	pkt->header[0] = 0x02;                                   // Audio Sample Packet
	pkt->header[1] = (uint8_t)((1u << nframes) - 1);         // layout=0 (2ch) | sample_present
	for (int i = 0; i < nframes; ++i) {
		unsigned f = (frame_ctr + (unsigned)i) % 192u;
		if (f == 0) pkt->header[2] |= (uint8_t)(1u << (4 + i));   // B.i: block start
		uint16_t l = (uint16_t)lr[2 * i + 0];
		uint16_t r = (uint16_t)lr[2 * i + 1];
		uint8_t *d = pkt->subpacket[i];
		d[0] = 0; d[1] = (uint8_t)l; d[2] = (uint8_t)(l >> 8);
		d[3] = 0; d[4] = (uint8_t)r; d[5] = (uint8_t)(r >> 8);
		unsigned vucl = iec_cs_bit(f, 1) << 2;               // V=0, U=0, C
		unsigned vucr = iec_cs_bit(f, 2) << 2;
		int pl = iec_par(d[1]) ^ iec_par(d[2]) ^ iec_par(vucl);
		int pr = iec_par(d[4]) ^ iec_par(d[5]) ^ iec_par(vucr);
		d[6] = (uint8_t)(vucl | ((unsigned)pl << 3) | (vucr << 4) | ((unsigned)pr << 7));
	}
}

// ---- TERC4 island layout (ported verbatim from the reference) --------------

// Lane 0: 32-bit header, 1 bit/pixel in nibble bit 2, plus the hv control bits.
void DVI_DI_RAMFUNC dvi_di_encode_header(uint32_t *dst, const dvi_data_packet_t *pkt,
                          int hv, bool first_packet) {
	int hv1 = hv | 8;
	if (!first_packet) hv = hv1;
	for (int i = 0; i < 4; ++i) {
		unsigned h = pkt->header[i];
		dst[0] = dvi_di_terc4x2(((h << 2) & 4) | hv,  ((h << 1) & 4) | hv1);
		dst[1] = dvi_di_terc4x2((h & 4) | hv1,        ((h >> 1) & 4) | hv1);
		dst[2] = dvi_di_terc4x2(((h >> 2) & 4) | hv1, ((h >> 3) & 4) | hv1);
		dst[3] = dvi_di_terc4x2(((h >> 4) & 4) | hv1, ((h >> 5) & 4) | hv1);
		dst += 4;
		hv = hv1;
	}
}

// Lanes 1 & 2: four subpackets, bit-permuted so each pixel's nibble spans the
// four subpackets (reference bit-twiddle).
void DVI_DI_RAMFUNC dvi_di_encode_subpacket(uint32_t *dst1, uint32_t *dst2,
                             const dvi_data_packet_t *pkt) {
	for (int i = 0; i < 8; ++i) {
		uint32_t v = ((uint32_t)pkt->subpacket[0][i] << 0)  |
		             ((uint32_t)pkt->subpacket[1][i] << 8)  |
		             ((uint32_t)pkt->subpacket[2][i] << 16) |
		             ((uint32_t)pkt->subpacket[3][i] << 24);
		uint32_t t = (v ^ (v >> 7)) & 0x00aa00aa; v = v ^ t ^ (t << 7);
		t = (v ^ (v >> 14)) & 0x0000cccc;          v = v ^ t ^ (t << 14);
		dst1[0] = dvi_di_terc4x2((v >> 0) & 15,  (v >> 16) & 15);
		dst1[1] = dvi_di_terc4x2((v >> 4) & 15,  (v >> 20) & 15);
		dst2[0] = dvi_di_terc4x2((v >> 8) & 15,  (v >> 24) & 15);
		dst2[1] = dvi_di_terc4x2((v >> 12) & 15, (v >> 28) & 15);
		dst1 += 2;
		dst2 += 2;
	}
}
