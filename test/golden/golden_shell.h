/* SPDX-FileCopyrightText: 2026 Ryan Barber and the ardopb contributors
 * SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#ifndef TEST_GOLDEN_GOLDEN_SHELL_H_
#define TEST_GOLDEN_GOLDEN_SHELL_H_

/*
 * Decoding samples through the assembled shell and printing each frame, shared
 * by shell_decode_wav and resample_decode_wav.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "codec/frame.h"
#include "shell/runtime.h"

#include "golden_wav.h"

/* One decoded frame, assembled from the observation stream. */
struct pending {
	bool have;
	uint8_t frame_type;
	int quality;
	char payload_hex[2 * 1024 + 1];
};

static void flush(struct pending *p)
{
	if (!p->have)
		return;
	const ardop_frame_spec *spec = ardop_frame_spec_for(p->frame_type);
	printf("%s\t%d\t%s\n", spec ? spec->name : "?", p->quality,
	       p->payload_hex);
	p->have = false;
	p->payload_hex[0] = '\0';
}

/* Observer: a RX_FRAME starts a frame (flushing the previous one); a RX_DATA
 * attaches its payload. Runtime emits RX_FRAME before the link step that emits
 * RX_DATA, so each data frame's payload lands on its own frame. */
static void observe(void *ctx, const ardop_obs *o)
{
	struct pending *p = ctx;
	switch (o->kind) {
	case ARDOP_OBS_RX_FRAME:
		flush(p);
		p->have = true;
		p->frame_type = o->frame_type;
		p->quality = o->quality;
		p->payload_hex[0] = '\0';
		break;
	case ARDOP_OBS_RX_DATA: {
		size_t off = 0;
		for (size_t i = 0; i < o->data_len
		     && off + 2 < sizeof(p->payload_hex); i++)
			off += (size_t)snprintf(p->payload_hex + off,
						sizeof(p->payload_hex) - off,
						"%02x", o->data[i]);
		break;
	}
	default:
		break;
	}
}

/* Returns false, having said why on stderr, if the runtime can't start. */
static bool decode_samples(const int16_t *samples, long nsamp)
{
	static ardop_runtime rt;
	if (!ardop_runtime_init(&rt, kRSLens, NUM_RSLENS)) {
		fprintf(stderr, "runtime init failed\n");
		return false;
	}
	rt.link.mode = ARDOP_MODE_RXO;   /* --decodewav: receive-only monitor. */

	static struct pending pending;
	ardop_runtime_observe(&rt, observe, &pending);

	uint64_t now = 1000000ull;
	for (long off = 0; off < nsamp; off += 1200) {
		long chunk = nsamp - off < 1200 ? nsamp - off : 1200;
		ardop_runtime_rx(&rt, samples + off, (size_t)chunk, now);
		now += (uint64_t)chunk;
	}
	flush(&pending);
	return true;
}

#endif /* TEST_GOLDEN_GOLDEN_SHELL_H_ */
