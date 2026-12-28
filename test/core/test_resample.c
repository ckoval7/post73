/* SPDX-License-Identifier: MIT */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <setjmp.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <cmocka.h>

#include "setup.h"

#include "shell/resample.h"

/*
 * The properties that make rate conversion safe to put in front of the
 * demodulator. The interesting one is the anti-alias assertion: it is stated as
 * a number in dB rather than "the filter exists", because a filter that is
 * present but too shallow fails silently -- it shows up as a worse decode rate
 * on resampling platforms, never as a crash.
 */

#define RATE_12K 12000.0
#define AMP 12000.0

/* Every rate sound hardware is commonly built for, but 12000 itself. */
static const unsigned kRates[] = {
	8000, 11025, 16000, 22050, 24000, 32000, 44100, 48000, 64000, 88200,
	96000, 176400, 192000, 352800, 384000, 705600, 768000,
};
#define NRATES (sizeof kRates / sizeof kRates[0])

/* Fill `n` samples of a sine at `hz`, sampled at `fs`. */
static void tone(int16_t *buf, size_t n, double hz, double fs, double amp)
{
	for (size_t i = 0; i < n; i++) {
		double v = amp * sin(2.0 * M_PI * hz * (double)i / fs);
		buf[i] = (int16_t)lrint(v);
	}
}

/* RMS of a run, skipping `skip` leading samples of filter transient. */
static double rms(const int16_t *buf, size_t n, size_t skip)
{
	double acc = 0.0;
	size_t count = 0;
	for (size_t i = skip; i < n; i++) {
		double v = (double)buf[i];
		acc += v * v;
		count++;
	}
	return count ? sqrt(acc / (double)count) : 0.0;
}

/*
 * THE anti-alias test.
 *
 * 7 kHz sampled at 48 kHz, decimated to 12 kHz, folds to 12000 - 7000 = 5000 Hz
 * -- squarely inside the modem's passband, where it would land on the busy
 * detector's spectrum and the demodulator's S/N estimate as pure noise. Taking
 * every fourth sample without filtering first would pass it through at full
 * amplitude.
 */
static void test_decimate_rejects_aliasing_energy(void **state)
{
	(void)state;
	enum { N = 4096 };
	static int16_t in[N];
	static int16_t out[N / 4];

	tone(in, N, 7000.0, 48000.0, AMP);

	ardop_resampler rs;
	assert_true(ardop_resample_init(&rs, ARDOP_RESAMPLE_DECIMATE, 48000));
	size_t n = ardop_resample(&rs, in, N, out);
	assert_int_equal(n, N / 4);

	double in_rms = rms(in, N, 0);
	double out_rms = rms(out, n, 64);   /* past the transient */
	double db = 20.0 * log10((out_rms + 1e-9) / in_rms);

	/* Better than 55 dB down. The design targets ~60; the margin is for
	 * float rounding, not for a filter that nearly works. */
	assert_true(db < -55.0);
}

/* The mirror: the passband itself must survive, or we have built a notch. */
static void test_decimate_preserves_passband(void **state)
{
	(void)state;
	enum { N = 4096 };
	static int16_t in[N];
	static int16_t out[N / 4];

	/* 2500 Hz -- the top of an ARDOP signal's occupied bandwidth. */
	tone(in, N, 2500.0, 48000.0, AMP);

	ardop_resampler rs;
	assert_true(ardop_resample_init(&rs, ARDOP_RESAMPLE_DECIMATE, 48000));
	size_t n = ardop_resample(&rs, in, N, out);

	double in_rms = rms(in, N, 0);
	double out_rms = rms(out, n, 64);
	double db = 20.0 * log10(out_rms / in_rms);

	assert_true(db > -0.5 && db < 0.5);
}

/*
 * 12000 Hz is the identity, bit for bit. A native 12 kHz device -- every Linux
 * `plughw` and the whole golden corpus path -- must be provably untouched by
 * anything in resample.c.
 */
static void test_ratio_one_is_bit_identical(void **state)
{
	(void)state;
	enum { N = 1024 };
	static int16_t in[N], out[N];
	for (size_t i = 0; i < N; i++)
		in[i] = (int16_t)((i * 2654435761u) >> 17);

	for (int d = 0; d < 2; d++) {
		ardop_resampler rs;
		assert_true(ardop_resample_init(&rs,
			d ? ARDOP_RESAMPLE_INTERPOLATE : ARDOP_RESAMPLE_DECIMATE,
			12000));
		memset(out, 0, sizeof(out));
		assert_int_equal(ardop_resample(&rs, in, N, out), N);
		assert_memory_equal(out, in, sizeof(in));
		assert_int_equal(ardop_resample_pending(&rs), 0);
		assert_int_equal(ardop_resample_flush(&rs, out, N), 0);
	}
}

/* Linear phase is the whole reason this is an FIR: a symmetric impulse response
 * has exactly constant group delay, so every carrier of a frame is delayed
 * identically and inter-carrier symbol timing cannot smear. */
static void test_filter_is_symmetric_for_every_rate(void **state)
{
	(void)state;
	for (size_t r = 0; r < NRATES; r++) {
		ardop_resampler rs;
		assert_true(ardop_resample_init(&rs, ARDOP_RESAMPLE_DECIMATE,
						kRates[r]));
		for (unsigned i = 0; i < rs.ntaps / 2; i++) {
			double a = rs.h[i], b = rs.h[rs.ntaps - 1u - i];
			assert_true(fabs(a - b) < 1e-7);
		}
	}
}

/* DC gain is unity both ways. A DC error is a level error on every sample, and
 * at a ratio with many filter phases each phase has to get it right. */
static void test_dc_gain(void **state)
{
	(void)state;
	enum { N = 512 };
	static int16_t in[N * ARDOP_RESAMPLE_MAX_M];
	static int16_t out[N * ARDOP_RESAMPLE_MAX_M];
	for (size_t i = 0; i < sizeof in / sizeof in[0]; i++)
		in[i] = 1000;

	for (size_t r = 0; r < NRATES; r++)
		for (int d = 0; d < 2; d++) {
			ardop_resampler rs;
			assert_true(ardop_resample_init(&rs,
				d ? ARDOP_RESAMPLE_INTERPOLATE
				  : ARDOP_RESAMPLE_DECIMATE, kRates[r]));
			size_t n = ardop_resample(&rs, in,
				d ? N : ardop_resample_in_for(&rs, N), out);
			assert_true(n >= N / 2);
			for (size_t i = n / 2; i < n; i++)
				assert_true(abs(out[i] - 1000) <= 2);
		}
}

/*
 * The clock property. However a stream is cut up, the same samples come out, and
 * their number is the exact ratio: ten seconds of device audio is ten seconds of
 * modem audio, not a sample more or less. A phase kept in floating point, or
 * restarted on each call, fails this.
 */
static void test_count_is_exact_however_it_is_cut(void **state)
{
	(void)state;
	enum { SECONDS = 10 };
	static int16_t in[44100 * SECONDS];
	static int16_t whole[12000 * SECONDS], cut[12000 * SECONDS];
	tone(in, 44100 * SECONDS, 1500.0, 44100.0, AMP);

	ardop_resampler rs;
	assert_true(ardop_resample_init(&rs, ARDOP_RESAMPLE_DECIMATE, 44100));
	assert_int_equal(ardop_resample(&rs, in, 44100 * SECONDS, whole),
			 12000 * SECONDS);

	ardop_resample_reset(&rs);
	size_t used = 0, made = 0;
	unsigned seed = 1;
	while (used < 44100 * SECONDS) {
		seed = seed * 1103515245u + 12345u;
		size_t n = (seed >> 16) % 1000u;
		if (n > 44100 * SECONDS - used)
			n = 44100 * SECONDS - used;
		size_t expect = ardop_resample_out_for(&rs, n);
		assert_int_equal(ardop_resample(&rs, in + used, n, cut + made),
				 expect);
		used += n;
		made += expect;
	}
	assert_int_equal(made, 12000 * SECONDS);
	assert_memory_equal(cut, whole, sizeof whole);
}

/* in_for and out_for are each other's limit, from any position in the ratio. */
static void test_in_for_never_overfills(void **state)
{
	(void)state;
	static const int16_t zero[ARDOP_RESAMPLE_MAX_M];
	int16_t out[ARDOP_RESAMPLE_MAX_M];
	for (size_t r = 0; r < NRATES; r++)
		for (int d = 0; d < 2; d++) {
			ardop_resampler rs;
			assert_true(ardop_resample_init(&rs,
				d ? ARDOP_RESAMPLE_INTERPOLATE
				  : ARDOP_RESAMPLE_DECIMATE, kRates[r]));
			for (int step = 0; step < 400; step++) {
				size_t n = ardop_resample_in_for(&rs, 120);
				assert_true(ardop_resample_out_for(&rs, n)
					    <= 120);
				assert_true(ardop_resample_out_for(&rs, n + 1u)
					    > 120);
				(void)ardop_resample(&rs, zero, 1, out);
			}
		}
}

/*
 * Interpolate then decimate must return the signal, and the *reason* this test
 * exists is the flush: the interpolator holds (ntaps-1)/2 output samples of
 * group delay that have been accepted and not yet emitted. A backend that
 * unkeys PTT without draining that clips the tail of every transmission.
 */
static void test_round_trip_and_flush_tail(void **state)
{
	(void)state;
	enum { N = 1200, TAIL = 12 };
	static int16_t src[N], up[(N + 2 * TAIL) * ARDOP_RESAMPLE_MAX_M];
	static int16_t down[N + 4 * TAIL];

	tone(src, N, 1000.0, RATE_12K, AMP);

	for (size_t r = 0; r < NRATES; r++) {
		if (kRates[r] < 12000)
			continue;       /* Its delay is not a whole sample. */
		ardop_resampler interp, dec;
		assert_true(ardop_resample_init(&interp,
			ARDOP_RESAMPLE_INTERPOLATE, kRates[r]));
		assert_true(ardop_resample_init(&dec, ARDOP_RESAMPLE_DECIMATE,
						kRates[r]));

		size_t nup = ardop_resample(&interp, src, N, up);
		assert_int_equal(nup, N * (size_t)kRates[r] / 12000u);

		/* The tail is TAIL modem samples long, and flush produces it. */
		size_t pending = ardop_resample_pending(&interp);
		assert_int_equal(pending,
				 (TAIL * kRates[r] + 11999u) / 12000u);
		assert_int_equal(ardop_resample_flush(&interp, up + nup,
						      pending), pending);

		size_t ndown = ardop_resample(&dec, up, nup + pending, down);
		assert_true(ndown >= N + TAIL);

		/* TAIL samples of group delay each way, and the last sample of
		 * the source is not reached without the flush. */
		const size_t delay = 2 * TAIL;
		double err = 0.0, ref = 0.0;
		for (size_t i = 128; i + delay < ndown && i < N - TAIL; i++) {
			double d = (double)down[i + delay] - (double)src[i];
			err += d * d;
			ref += (double)src[i] * (double)src[i];
		}
		assert_true(10.0 * log10(ref / (err + 1e-9)) > 40.0);
	}
}

/* Interpolation overshoots source peaks; the conversion back to int16 must
 * clamp. A wrap would turn an overshoot into a full-scale discontinuity --
 * splatter, radiated, and invisible to -Wconversion. */
static void test_interpolate_saturates_instead_of_wrapping(void **state)
{
	(void)state;
	enum { N = 256, M = 4 };
	static int16_t in[N], out[N * M];

	/* A square wave at full scale: maximum Gibbs overshoot. */
	for (size_t i = 0; i < N; i++)
		in[i] = (i / 8) % 2 ? 32767 : -32768;

	ardop_resampler rs;
	assert_true(ardop_resample_init(&rs, ARDOP_RESAMPLE_INTERPOLATE,
					12000 * M));
	size_t n = ardop_resample(&rs, in, N, out);

	/* Nothing wrapped: a wrap turns a positive overshoot into a large
	 * negative sample, so adjacent extremes never straddle zero by more
	 * than the waveform itself does. */
	for (size_t i = 1; i < n; i++) {
		if (out[i - 1] > 30000)
			assert_true(out[i] > -30000);
		if (out[i - 1] < -30000)
			assert_true(out[i] < 30000);
	}
}

static void test_init_rejects_unsupported_rates(void **state)
{
	(void)state;
	static const unsigned bad[] = {0, 7999, 47999, 768001, 4294967295u};
	ardop_resampler rs;
	for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
		assert_false(ardop_resample_init(&rs, ARDOP_RESAMPLE_DECIMATE,
						 bad[i]));
		assert_false(ardop_resample_init(&rs, ARDOP_RESAMPLE_INTERPOLATE,
						 bad[i]));
	}
}

/*
 * The anti-alias test at the ratio that is not a whole number. 13.5 kHz at
 * 44.1 kHz folds onto 1500 Hz, the middle of the passband; and going the other
 * way, a 1500 Hz tone must not leave the station with its image at 10.5 kHz.
 */
static void test_44100_neither_aliases_nor_images(void **state)
{
	(void)state;
	enum { N = 44100 };
	static int16_t in[N], out[N];

	ardop_resampler rs;
	tone(in, N, 13500.0, 44100.0, AMP);
	assert_true(ardop_resample_init(&rs, ARDOP_RESAMPLE_DECIMATE, 44100));
	size_t n = ardop_resample(&rs, in, N, out);
	assert_true(rms(out, n, 64) < rms(in, N, 0) / 560.0);    /* -55 dB */

	tone(in, 12000, 1500.0, RATE_12K, AMP);
	assert_true(ardop_resample_init(&rs, ARDOP_RESAMPLE_INTERPOLATE, 44100));
	n = ardop_resample(&rs, in, 12000, out);
	assert_int_equal(n, N);
	double re = 0.0, im = 0.0;
	for (size_t i = N / 2; i < N; i++) {        /* Whole cycles of both. */
		double a = 2.0 * M_PI * 10500.0 * (double)i / 44100.0;
		re += out[i] * cos(a);
		im += out[i] * sin(a);
	}
	double image = sqrt(re * re + im * im) / (N / 4.0);
	assert_true(image < AMP / 560.0);
}

int main(void)
{
	ardop_test_setup();
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(test_decimate_rejects_aliasing_energy),
		cmocka_unit_test(test_decimate_preserves_passband),
		cmocka_unit_test(test_ratio_one_is_bit_identical),
		cmocka_unit_test(test_filter_is_symmetric_for_every_rate),
		cmocka_unit_test(test_dc_gain),
		cmocka_unit_test(test_round_trip_and_flush_tail),
		cmocka_unit_test(test_interpolate_saturates_instead_of_wrapping),
		cmocka_unit_test(test_init_rejects_unsupported_rates),
		cmocka_unit_test(test_count_is_exact_however_it_is_cut),
		cmocka_unit_test(test_in_for_never_overfills),
		cmocka_unit_test(test_44100_neither_aliases_nor_images),
	};
	return cmocka_run_group_tests(tests, NULL, NULL);
}
