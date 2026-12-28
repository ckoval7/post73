/* SPDX-License-Identifier: MIT */
/*
 * core_decode_wav -- decode a WAV through the rebuilt core demodulator.
 *
 * Reads a mono 16-bit PCM WAV at 12000 Hz, pushes it through
 * `ardop_demod_push` in receive-only (RXO) mode -- the same session-independent
 * frame-type acceptance that `--decodewav` uses -- and prints every recovered
 * frame as one line:
 *
 *     <frame_type_name>\t<payload_hex>
 *
 * A control frame with no payload prints an empty hex field. If nothing
 * decodes, nothing is printed. This is the C half of the golden-WAV
 * conformance check: `test_golden_core.py` gunzips each frozen recording,
 * feeds it here, and compares the output to the manifest's decode result --
 * making the real, recorded ardopcf audio an external oracle for the core RX
 * chain. See test/golden/README.md.
 *
 * The harness is pure core: it links only core/ objects. The candidate
 * frame-type set is built from the core frame table (every byte that names a
 * valid type), which is exactly the inherited `bytValidFrameTypesALL` set --
 * RXO decode minimises distance over it, so only the set matters, not order.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "codec/frame.h"
#include "codec/rs.h"
#include "modem/demodulate.h"

#include "golden_wav.h"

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
		for (size_t e = 0; e < ne; e++) {
			if (debug) {
				const char *k =
					evs[e].kind == ARDOP_EV_LEADER_DETECTED
						? "LEADER"
					: evs[e].kind == ARDOP_EV_FRAME_DECODED
						? "DECODED"
						: "BAD";
				const ardop_frame_spec *s =
					ardop_frame_spec_for(evs[e].frame_type);
				fprintf(stderr, "  [%s] type=%02x %s off=%.1f "
					"sn=%d len=%d\n", k, evs[e].frame_type,
					s ? s->name : "?", (double)evs[e].offset_hz,
					evs[e].sn, evs[e].data_len);
			}
			if (evs[e].kind != ARDOP_EV_FRAME_DECODED)
				continue;
			const ardop_frame_spec *spec =
				ardop_frame_spec_for(evs[e].frame_type);
			printf("%s\t%d\t", spec ? spec->name : "?",
			       evs[e].quality);
			for (int i = 0; i < evs[e].data_len; i++)
				printf("%02x", evs[e].data[i]);
			printf("\n");
		}
	}

	free(samples);
	return 0;
}
