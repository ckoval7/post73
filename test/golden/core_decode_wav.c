/* SPDX-License-Identifier: MIT */
/*
 * core_decode_wav -- decode a WAV through the demodulator alone, to find frames in
 * a recording for add_field_case.py. Not a test.
 *
 * Takes a mono 16-bit 12000 Hz WAV and prints a line for every decoded frame:
 *
 *     <frame_type_name>\t<quality>\t<payload_hex>
 *
 * With CORE_DECODE_DEBUG set it also shows, on stderr, at which sample each leader
 * and frame was found.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "codec/frame.h"
#include "codec/rs.h"
#include "modem/demodulate.h"

#include "golden_wav.h"

static const char *type_name(uint8_t type)
{
	const ardop_frame_spec *spec = ardop_frame_spec_for(type);
	return spec ? spec->name : "?";
}

static const char *kind_name(ardop_event_kind kind)
{
	switch (kind) {
	case ARDOP_EV_LEADER_DETECTED: return "LEADER";
	case ARDOP_EV_FRAME_DECODED:   return "DECODED";
	default:                       return "BAD";
	}
}

static void print_event(const ardop_event *ev, int debug)
{
	if (debug)
		fprintf(stderr, "  [%s] type=%02x %s off=%.1f sn=%d len=%d\n",
			kind_name(ev->kind), ev->frame_type,
			type_name(ev->frame_type), (double)ev->offset_hz,
			ev->sn, ev->data_len);
	if (ev->kind != ARDOP_EV_FRAME_DECODED)
		return;
	printf("%s\t%d\t", type_name(ev->frame_type), ev->quality);
	for (int i = 0; i < ev->data_len; i++)
		printf("%02x", ev->data[i]);
	printf("\n");
}

int main(int argc, char **argv)
{
	if (argc != 2) {
		fprintf(stderr, "usage: %s file.wav\n", argv[0]);
		return 2;
	}

	long nsamp = 0;
	int16_t *samples = load_samples(argv[1], &nsamp);
	if (!samples)
		return 2;

	static ardop_rs rs;
	if (!ardop_rs_init(&rs, kRSLens, NUM_RSLENS)) {
		fprintf(stderr, "rs init failed\n");
		free(samples);
		return 2;
	}

	/* Candidate frame types: every byte the core frame table names as valid.
	 * This is the bytValidFrameTypesALL set; RXO decode minimises distance
	 * over it, so the set is what matters, not the order. */
	static uint8_t valid_types[256];
	int valid_len = 0;
	for (int b = 0; b < 256; b++)
		if (ardop_frame_spec_for((uint8_t)b))
			valid_types[valid_len++] = (uint8_t)b;

	static ardop_demod d;
	ardop_demod_init(&d, 100, 5);
	d.rs = &rs;
	d.ft_ctx.valid_types = valid_types;
	d.ft_ctx.valid_len = valid_len;
	d.ft_ctx.session_id = 0;
	d.ft_ctx.pending = false;
	d.ft_ctx.arq_connected = false;
	d.ft_ctx.last_arq_session_id = 0;
	d.ft_ctx.rxo = true;   /* --decodewav mode: session-independent decode */

	/* Push in 1200-sample blocks, the inherited capture granularity. Time
	 * advances as a sample count (the one clock); start past the
	 * full-search gate so the leader search runs on the first block. */
	int debug = getenv("CORE_DECODE_DEBUG") != NULL;
	uint64_t now = 1000000ull;
	for (long off = 0; off < nsamp; off += 1200) {
		long chunk = nsamp - off < 1200 ? nsamp - off : 1200;
		ardop_event evs[8];
		size_t ne = ardop_demod_push(&d, samples + off, (size_t)chunk,
					     now, evs, 8);
		now += (uint64_t)chunk;
		if (debug)
			fprintf(stderr, "push off=%ld state=%d fmlen=%d rawlen=%d "
				"symleft=%d ne=%zu\n", off, d.state,
				d.filtered_mixed_len, d.raw_len, d.symbols_left,
				ne);
		for (size_t e = 0; e < ne; e++)
			print_event(&evs[e], debug);
	}

	free(samples);
	return 0;
}
