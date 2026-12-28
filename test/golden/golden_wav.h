/* SPDX-FileCopyrightText: 2026 Ryan Barber and the ardopb contributors
 * SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#ifndef TEST_GOLDEN_GOLDEN_WAV_H_
#define TEST_GOLDEN_GOLDEN_WAV_H_

/*
 * Reading a golden recording, shared by the *_decode_wav harnesses. Everything
 * is static because each harness is built from a single source file.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Every RS parity length any frame type uses (from ALSASound.c's init call). */
static const int kRSLens[] = {2, 4, 8, 16, 32, 36, 50, 64};
#define NUM_RSLENS ((int)(sizeof kRSLens / sizeof kRSLens[0]))

/* Read a whole file into a malloc'd buffer. Returns bytes read, or -1. */
static long read_file(const char *path, uint8_t **out)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return -1;
	if (fseek(f, 0, SEEK_END) != 0) {
		fclose(f);
		return -1;
	}
	long n = ftell(f);
	if (n < 0 || fseek(f, 0, SEEK_SET) != 0) {
		fclose(f);
		return -1;
	}
	uint8_t *buf = malloc((size_t)n);
	if (!buf) {
		fclose(f);
		return -1;
	}
	if (n > 0 && fread(buf, 1, (size_t)n, f) != (size_t)n) {
		free(buf);
		fclose(f);
		return -1;
	}
	fclose(f);
	*out = buf;
	return n;
}

static uint32_t rd_u32(const uint8_t *p) {
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
	       (uint32_t)p[3] << 24;
}
static uint16_t rd_u16(const uint8_t *p) {
	return (uint16_t)((uint16_t)p[0] | (uint16_t)p[1] << 8);
}

/* Locate the 12 kHz mono 16-bit PCM samples in a RIFF/WAVE file. */
static int find_pcm(const uint8_t *buf, long len, const int16_t **pcm,
		    long *nsamp)
{
	if (len < 12 || memcmp(buf, "RIFF", 4) != 0 ||
	    memcmp(buf + 8, "WAVE", 4) != 0)
		return -1;

	uint16_t channels = 0, bits = 0;
	uint32_t rate = 0;
	long pos = 12;
	while (pos + 8 <= len) {
		const uint8_t *ck = buf + pos;
		uint32_t sz = rd_u32(ck + 4);
		long body = pos + 8;
		if (memcmp(ck, "fmt ", 4) == 0 && sz >= 16 && body + 16 <= len) {
			channels = rd_u16(buf + body + 2);
			rate = rd_u32(buf + body + 4);
			bits = rd_u16(buf + body + 14);
		} else if (memcmp(ck, "data", 4) == 0) {
			long avail = len - body;
			long n = (long)sz < avail ? (long)sz : avail;
			if (channels != 1 || bits != 16 || rate != 12000)
				return -1;
			*pcm = (const int16_t *)(buf + body);
			*nsamp = n / 2;
			return 0;
		}
		/*
		 * Chunks are word-aligned.
		 *
		 * Widen deliberately instead of letting the usual arithmetic
		 * conversions run. `sz` is uint32_t and `long` is 32 bits on
		 * Windows (LLP64), so `body + sz` would be evaluated unsigned
		 * and converted back to signed -- which is a warning there and
		 * silently fine on Linux, where `long` is 64 bits and uint32_t
		 * widens harmlessly. Rejecting a chunk that runs past the end
		 * of the file catches a malformed header and keeps the widened
		 * value in range on both.
		 */
		long remain = len - body;   /* >= 0: body <= len above. */
		if ((uint64_t)sz > (uint64_t)remain)
			return -1;
		pos = body + (long)sz + (long)(sz & 1u);
	}
	return -1;
}

/*
 * Load a WAV into a malloc'd buffer the caller frees. Returns NULL, having said
 * why on stderr, if it can't.
 *
 * The frozen recordings are trimmed to the frame with little trailing silence,
 * but the streaming demod holds back ~1.5 characters of look-ahead, so the last
 * symbol of a frame cannot be flushed until more samples arrive. A live capture
 * always provides them (silence after the frame); reproduce that by copying the
 * PCM into a zero-padded buffer.
 */
static int16_t *load_samples(const char *path, long *nsamp)
{
	uint8_t *buf = NULL;
	long len = read_file(path, &buf);
	if (len < 0) {
		fprintf(stderr, "cannot read %s\n", path);
		return NULL;
	}

	const int16_t *pcm = NULL;
	long n = 0;
	if (find_pcm(buf, len, &pcm, &n) != 0) {
		fprintf(stderr, "%s: not a mono 16-bit 12 kHz WAV\n", path);
		free(buf);
		return NULL;
	}

	int16_t *samples = calloc((size_t)n + 4800, sizeof *samples);
	if (samples) {
		memcpy(samples, pcm, (size_t)n * sizeof *samples);
		*nsamp = n + 4800;
	} else {
		fprintf(stderr, "out of memory\n");
	}
	free(buf);
	return samples;
}

#endif /* TEST_GOLDEN_GOLDEN_WAV_H_ */
