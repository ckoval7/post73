/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <setjmp.h>
#include <math.h>
#include <string.h>
#include <cmocka.h>

#include "setup.h"
#include "valid_types.h"

#include "codec/crc.h"
#include "codec/dataframe.h"
#include "codec/frame.h"
#include "codec/rs.h"
#include "link/frames.h"
#include "modem/demodulate.h"
#include "modem/modulate.h"
#include "modem/softdecode.h"

/*
 * Weak signals: the search for frames the plain receiver misses, and the second
 * decoding attempt. As much of this is about what must not be heard as about
 * what must, because a frame made up out of noise can end a session.
 */

#define SESSION 0x5A
#define LEAD_IN 6000
#define TAIL 6000

static uint64_t g_rng = 1;

static double uniform(void)
{
	g_rng ^= g_rng >> 12;
	g_rng ^= g_rng << 25;
	g_rng ^= g_rng >> 27;
	return ((double)(uint32_t)((g_rng * 2685821657736338717ULL) >> 32)
		+ 1.0) / 4294967297.0;
}

static double gauss(void)
{
	return sqrt(-2.0 * log(uniform())) * cos(6.283185307 * uniform());
}

static ardop_rs g_rs;
static int16_t g_audio[ARDOP_MOD_MAX_SAMPLES];

/* A receiver in a session. */
static ardop_demod *receiver(void)
{
	static ardop_demod d;

	build_valid_types();
	assert_true(ardop_rs_init(&g_rs, kRSLens, NUM_RSLENS));
	ardop_demod_init(&d, 100, 5);
	d.rs = &g_rs;
	d.ft_ctx.valid_types = g_valid_types;
	d.ft_ctx.valid_len = g_valid_len;
	d.ft_ctx.session_id = SESSION;
	d.ft_ctx.last_arq_session_id = SESSION;
	d.ft_ctx.arq_connected = true;
	return &d;
}

/* Add noise of the given RMS to n samples, shrinking the signal to fit. */
static void add_noise(int16_t *x, size_t n, double scale, double rms)
{
	for (size_t i = 0; i < n; i++) {
		double v = scale * x[i] + rms * gauss();

		x[i] = (int16_t)lrint(fmax(-32767, fmin(32767, v)));
	}
}

/* The data noisy_frame() sends. */
static uint8_t g_payload[16] = "weak signal";

/*
 * A frame with quiet before and after, in noise. snr_db is in 2500 Hz, the way
 * S/N is usually quoted. Returns the number of samples.
 */
static size_t noisy_frame(uint8_t type, uint8_t session, double snr_db)
{
	static ardop_mod mod;
	uint8_t frame[1024];
	size_t len;

	if (ardop_frame_is_data(type)) {
		int n = ardop_encode_data_frame(&g_rs, type, session, g_payload,
						sizeof(g_payload), frame);
		assert_true(n > 0);
		len = (size_t)n;
	} else {
		len = ardop_encode_control(type, session, frame);
	}
	memset(g_audio, 0, sizeof(g_audio));
	ardop_mod_init(&mod, 100);
	assert_true(ardop_mod_begin(&mod, type, frame, len, 240,
				    &g_audio[LEAD_IN],
				    ARDOP_MOD_MAX_SAMPLES - LEAD_IN - TAIL));
	size_t n = ardop_mod_pull(&mod, &g_audio[LEAD_IN],
				  ARDOP_MOD_MAX_SAMPLES - LEAD_IN - TAIL);

	double power = 0;
	for (size_t i = 0; i < n; i++)
		power += (double)g_audio[LEAD_IN + i] * g_audio[LEAD_IN + i];
	double scale = 0.2;
	double noise = scale * sqrt(power / (double)n * 6000 / 2500
				    / pow(10, snr_db / 10));
	n += LEAD_IN + TAIL;
	add_noise(g_audio, n, scale, noise);
	return n;
}

/* What the last frame listen() heard said about the weak receiver, and whether
 * it was one that couldn't be read but looked like a repeat. */
static bool g_weak_found;
static bool g_weak_read;
static bool g_bad;
static bool g_repeat;

/* Feed n samples; returns how many frames came out, and the last one's type. */
static int listen(ardop_demod *d, size_t n, uint64_t *now, int *type)
{
	int frames = 0;

	g_weak_found = false;
	g_weak_read = false;
	for (size_t off = 0; off < n; off += 1200) {
		size_t chunk = n - off < 1200 ? n - off : 1200;
		ardop_event ev[8];
		size_t ne = ardop_demod_push(d, &g_audio[off], chunk, *now, ev,
					     8);

		*now += chunk;
		for (size_t e = 0; e < ne; e++) {
			if (ev[e].kind != ARDOP_EV_FRAME_DECODED
			    && ev[e].kind != ARDOP_EV_FRAME_BAD)
				continue;
			frames++;
			*type = ev[e].frame_type;
			g_weak_found = ev[e].weak_found;
			g_weak_read = ev[e].weak_read;
			g_bad = ev[e].kind == ARDOP_EV_FRAME_BAD;
			g_repeat = ev[e].repeat;
		}
	}
	return frames;
}

/* ACKs and NAKs at -11 dB, where the plain receiver hears nearly none. */
static void test_weak_acks_are_heard(void **state)
{
	(void)state;
	int heard = 0;

	for (int i = 0; i < 20; i++) {
		uint8_t sent = i & 1 ? 0xF4 : 0x0C;
		uint64_t now = 1000000;
		int got = -1;

		g_rng = 1000u + (uint64_t)i;
		ardop_demod *d = receiver();
		size_t n = noisy_frame(sent, SESSION, -11);
		if (listen(d, n, &now, &got) == 0)
			continue;
		/* The reported quality may be off by a step, but an ACK must
		 * never be read as a NAK or the other way round. */
		assert_int_equal(got & 0xE0, sent & 0xE0);
		heard++;
	}
	assert_in_range(heard, 17, 20);
}

/* A frame is reported once, whichever receiver found it. */
static void test_frame_is_reported_once(void **state)
{
	(void)state;
	static const double snrs[] = {20, 0, -6, -9};

	for (size_t i = 0; i < sizeof(snrs) / sizeof(snrs[0]); i++) {
		uint64_t now = 1000000;
		int got = -1;

		g_rng = 77u + i;
		ardop_demod *d = receiver();
		size_t n = noisy_frame(0xF4, SESSION, snrs[i]);
		assert_int_equal(listen(d, n, &now, &got), 1);
		assert_int_equal(got & 0xE0, 0xE0);
	}
}

/* The debug log credits the weak receiver only when it was needed: to find an
 * ACK, and to read a data frame. */
static void test_weak_receiver_is_credited(void **state)
{
	(void)state;

	for (int weak = 0; weak < 2; weak++) {
		int found = 0;
		int read = 0;

		for (int i = 0; i < 20; i++) {
			uint64_t now = 1000000;
			int got = -1;

			g_rng = 1000u + (uint64_t)i;
			ardop_demod *d = receiver();
			size_t n = noisy_frame(0xF4, SESSION, weak ? -11 : 20);
			listen(d, n, &now, &got);
			found += g_weak_found ? 1 : 0;
			assert_false(g_weak_read);   /* An ACK has no data. */

			d = receiver();
			n = noisy_frame(0x42, SESSION, weak ? -3 : 20);
			listen(d, n, &now, &got);
			read += g_weak_read ? 1 : 0;
		}
		assert_in_range(found, weak ? 12 : 0, weak ? 20 : 0);
		assert_in_range(read, weak ? 8 : 0, weak ? 20 : 0);
	}
}

/* Another pair's frames are not ours, however strong or weak. */
static void test_other_sessions_are_ignored(void **state)
{
	(void)state;
	static const uint8_t types[] = {0xF4, 0x0C, 0x23, 0x29, 0x2C};

	for (int snr = -12; snr <= 18; snr += 10)
		for (size_t i = 0; i < sizeof(types); i++) {
			uint64_t now = 1000000;
			int got = -1;

			g_rng = 500u + i;
			ardop_demod *d = receiver();
			size_t n = noisy_frame(types[i], SESSION ^ 0xE7, snr);
			assert_int_equal(listen(d, n, &now, &got), 0);
		}
}

/*
 * Weak ACKs of other pairs, whatever their session id. One of them read as ours
 * loses data. Some ids are too close to ours to tell apart in noise, but without
 * asking whose id fits best, about a quarter of these come through.
 */
static void test_weak_acks_of_others_are_ignored(void **state)
{
	(void)state;
	int heard = 0;

	for (int i = 0; i < 100; i++) {
		uint64_t now = 1000000;
		int got = -1;

		g_rng = 7000u + (uint64_t)i;
		ardop_demod *d = receiver();
		d->ft_ctx.sending = true;
		uint8_t id = (uint8_t)(SESSION + 1 + (i * 37) % 255);
		size_t n = noisy_frame((uint8_t)(0xE0 + i % 32), id, -9);
		heard += listen(d, n, &now, &got);
	}
	assert_in_range(heard, 0, 8);
}

/* Nothing is heard in five minutes of noise, half of it with a carrier. */
static void test_noise_is_not_a_frame(void **state)
{
	(void)state;
	enum { SECONDS = 5, N = SECONDS * 12000 };
	ardop_demod *d = receiver();
	uint64_t now = 1000000;
	int got = -1;

	g_rng = 4242;
	for (int i = 0; i < 300 / SECONDS; i++) {
		double hz = 1400 + 200 * uniform();
		double level = i & 1 ? 5000 + 15000 * uniform() : 0;

		for (int k = 0; k < N; k++)
			g_audio[k] = (int16_t)lrint(
				level * sin(6.283185307 * hz * k / 12000));
		add_noise(g_audio, N, 0.2, 3000);
		assert_int_equal(listen(d, N, &now, &got), 0);
	}
}

/* Known bad positions cost one parity byte each instead of two. */
static void test_rs_erasures(void **state)
{
	(void)state;
	static ardop_rs rs;
	uint8_t sent[99];
	uint8_t got[99];
	uint8_t erased[32];

	assert_true(ardop_rs_init(&rs, kRSLens, NUM_RSLENS));
	for (int i = 0; i < 67; i++)
		sent[i] = (uint8_t)(i * 37 + 5);
	assert_int_equal(ardop_rs_append(&rs, sent, 67, 32), 0);

	/* 20 erasures and 6 errors use all 32. */
	memcpy(got, sent, sizeof(got));
	for (int i = 0; i < 26; i++)
		got[i * 3] ^= (uint8_t)(i + 1);
	for (int i = 0; i < 20; i++)
		erased[i] = (uint8_t)(i * 3);
	assert_int_equal(ardop_rs_correct_erasures(&rs, got, 99, 32, erased, 20),
			 26);
	assert_memory_equal(got, sent, sizeof(sent));

	/* One error more is too many, and leaves the data alone. */
	uint8_t before[99];
	for (int i = 0; i < 27; i++)
		got[i * 3] ^= (uint8_t)(i + 1);
	memcpy(before, got, sizeof(got));
	assert_int_equal(ardop_rs_correct_erasures(&rs, got, 99, 32, erased, 20),
			 -1);
	assert_memory_equal(got, before, sizeof(got));
	assert_int_equal(ardop_rs_correct_erasures(&rs, got, 99, 32, erased, 33),
			 -2);
}

/* Random symbols never add up to a frame. */
static void test_garbage_is_not_data(void **state)
{
	(void)state;
	static float llr[ARDOP_DEMOD_MAX_LLR];
	uint8_t raw[256];

	assert_true(ardop_rs_init(&g_rs, kRSLens, NUM_RSLENS));
	g_rng = 99;
	for (int t = 0; t < 2000; t++) {
		for (int i = 0; i < 23 * 4 * 4; i++)
			llr[i] = (float)-log(uniform());
		assert_false(ardop_soft_rs_decode(&g_rs, llr, 2, 16, 4, 0x48,
						  raw));
	}
}

/*
 * A block can pass the parity and the CRC by luck, since many candidates are
 * tried. It also has to be near what was heard: corrections to symbols that were
 * in doubt are believed, corrections to symbols that came in clearly are not.
 */
static void test_unlikely_corrections_are_refused(void **state)
{
	(void)state;
	enum { DATA = 16, PARITY = 4, TOTAL = DATA + PARITY + 3 };
	uint8_t block[TOTAL];
	uint8_t raw[256];
	float llr[TOTAL * 4 * 4];

	assert_true(ardop_rs_init(&g_rs, kRSLens, NUM_RSLENS));
	block[0] = DATA;
	for (int i = 1; i <= DATA; i++)
		block[i] = (uint8_t)(i * 37);
	ardop_crc16_trailer(block, DATA + 1, 0x48, &block[DATA + 1]);
	assert_int_equal(ardop_rs_append(&g_rs, block, DATA + 3, PARITY), 0);

	for (int clear = 0; clear < 2; clear++) {
		for (int s = 0; s < TOTAL * 4; s++) {
			int sent = (block[s / 4] >> (6 - 2 * (s % 4))) & 3;
			bool wrong = s / 4 == 5 || s / 4 == 9;

			for (int k = 0; k < 4; k++)
				llr[4 * s + k] = k == sent ? 0.0f : -20.0f;
			/* Two bytes were heard wrong, faintly or clearly. */
			if (wrong)
				llr[4 * s + (sent ^ 1)] = clear ? 10.0f : 1.0f;
		}
		assert_int_equal(ardop_soft_rs_decode(&g_rs, llr, 2, DATA,
						      PARITY, 0x48, raw),
				 !clear);
	}
	assert_memory_equal(raw, block, TOTAL);
}

/*
 * After a frame has been read, copies come in whose type is clear and whose data
 * can't be read. Those with the same data are repeats, those with other data are
 * not, whatever their type says.
 */
static void test_unreadable_repeats_are_known(void **state)
{
	(void)state;
	static const uint8_t types[] = {0x48, 0x42};
	static const uint8_t first[16] = "weak signal";
	enum { DATA_START = LEAD_IN + 22 * 240 };
	int bad[2] = {0};
	int repeats[2] = {0};

	for (int i = 0; i < 40; i++) {
		uint64_t now = 1000000;
		int got = -1;
		int fresh = i & 1;
		uint8_t type = types[i / 2 % 2];

		g_rng = 3000u + (uint64_t)i;
		ardop_demod *d = receiver();
		memcpy(g_payload, first, sizeof(first));
		size_t n = noisy_frame(type, SESSION, 20);
		assert_int_equal(listen(d, n, &now, &got), 1);
		assert_false(g_bad);

		for (int k = 0; fresh && k < 16; k++)
			g_payload[k] = (uint8_t)(256 * uniform());
		n = noisy_frame(type, SESSION, 20);
		add_noise(&g_audio[DATA_START], n - DATA_START, 0.3, 4500);
		if (listen(d, n, &now, &got) == 0 || !g_bad)
			continue;
		bad[fresh]++;
		repeats[fresh] += g_repeat ? 1 : 0;
	}
	memcpy(g_payload, first, sizeof(first));
	assert_in_range(bad[0], 5, 20);
	assert_in_range(bad[1], 5, 20);
	assert_in_range(repeats[0] * 10, bad[0] * 6, bad[0] * 10);
	assert_int_equal(repeats[1], 0);
}

/* How many of ten weak frames are heard while it's our turn, or theirs. */
static int heard_in_turn(uint8_t type, bool sending)
{
	int heard = 0;

	for (int i = 0; i < 10; i++) {
		uint64_t now = 1000000;
		int got = -1;

		g_rng = 500u + (uint64_t)i;
		ardop_demod *d = receiver();
		d->ft_ctx.sending = sending;
		d->ft_ctx.receiving = !sending;
		size_t n = noisy_frame(type, SESSION, -11);
		heard += listen(d, n, &now, &got);
	}
	return heard;
}

/* Which frames can come depends on whose turn it is: an ACK for the sender, an
 * IDLE for the receiver. */
static void test_whose_turn_it_is(void **state)
{
	(void)state;

	assert_in_range(heard_in_turn(0xF4, true), 7, 10);
	assert_in_range(heard_in_turn(0x24, true), 0, 1);
	assert_in_range(heard_in_turn(0x24, false), 7, 10);
	assert_in_range(heard_in_turn(0xF4, false), 0, 1);
}

/*
 * A NAK read as an ACK loses data. The strength here changes and flips sign ten
 * times a second, faster than most real paths, so parts of a frame say the wrong
 * thing. With no test of how clear a match is, two of these come out as ACKs.
 */
static void test_faded_naks_are_not_acks(void **state)
{
	(void)state;
	int heard = 0;

	for (int i = 400; i < 440; i++) {
		uint64_t now = 1000000;
		int got = -1;

		g_rng = 9000u + (uint64_t)i;
		ardop_demod *d = receiver();
		d->ft_ctx.sending = true;
		size_t n = noisy_frame((uint8_t)(i & 0x1F), SESSION, 30);
		double noise = 0;
		for (size_t k = 0; k < n; k++)
			noise += (double)g_audio[k] * g_audio[k];
		noise = sqrt(noise / (double)n * 6000 / 2500 / pow(10, -0.6));
		double from = gauss();
		double to = gauss();
		for (size_t k = 0; k < n; k++) {
			double at = (double)(k % 1200) / 1200;

			if (k % 1200 == 0) {
				from = to;
				to = gauss();
			}
			double v = g_audio[k] * (from + (to - from) * at)
				   + noise * gauss();
			g_audio[k] = (int16_t)lrint(fmax(-32767,
							 fmin(32767, v)));
		}
		if (listen(d, n, &now, &got) == 0)
			continue;
		assert_true(got < 0xE0);
		heard++;
	}
	assert_in_range(heard, 15, 40);
}

int main(void)
{
	ardop_test_setup();
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(test_weak_acks_are_heard),
		cmocka_unit_test(test_frame_is_reported_once),
		cmocka_unit_test(test_weak_receiver_is_credited),
		cmocka_unit_test(test_other_sessions_are_ignored),
		cmocka_unit_test(test_weak_acks_of_others_are_ignored),
		cmocka_unit_test(test_noise_is_not_a_frame),
		cmocka_unit_test(test_rs_erasures),
		cmocka_unit_test(test_garbage_is_not_data),
		cmocka_unit_test(test_unlikely_corrections_are_refused),
		cmocka_unit_test(test_unreadable_repeats_are_known),
		cmocka_unit_test(test_whose_turn_it_is),
		cmocka_unit_test(test_faded_naks_are_not_acks),
	};
	return cmocka_run_group_tests(tests, NULL, NULL);
}
