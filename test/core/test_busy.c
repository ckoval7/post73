/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <cmocka.h>

#include "setup.h"

#include "modem/busy.h"

/* The widest search the detector makes: 2000 Hz plus 200 Hz of tuning either
 * way, which its limits cut to 201 bins. */
#define WIDEST_BW_HZ 2000
#define WIDEST_TUNING_HZ 200

static bool run(const float *mag, int calls)
{
	ardop_busy_detector b = {0};
	bool busy = false;
	for (int i = 0; i < calls; i++)
		busy = ardop_busy_detect_spectrum(&b, mag, WIDEST_BW_HZ,
						  ARDOP_BW_2000,
						  WIDEST_TUNING_HZ, 5,
						  10000u + 85u * (uint32_t)i);
	return busy;
}

/* A flat band is clear, and one signal makes it busy, even in the last bins
 * that are searched. */
static void test_widest_search_covers_its_edge(void **state)
{
	(void)state;
	float mag[ARDOP_BUSY_MAG_BINS];
	for (int i = 0; i < ARDOP_BUSY_MAG_BINS; i++)
		mag[i] = 1.0f;
	assert_false(run(mag, 10));

	for (int i = 196; i <= 203; i++)
		mag[i] = 1000.0f;
	assert_true(run(mag, 10));
}

#define FILTER_LOW 60     /* About 1000 to 2000 Hz. */
#define FILTER_HIGH 146

/* What a radio with a 1 kHz receive filter sends: @p noise in the filter, and
 * outside it what rounding to 16 bits leaves, or 80 dB less than inside. */
static void fill_filtered(float *mag, float noise)
{
	for (int i = 0; i < ARDOP_BUSY_MAG_BINS; i++)
		mag[i] = i >= FILTER_LOW && i <= FILTER_HIGH ? noise : 22.0f + noise * 1e-8f;
}

/* Noise is clear however narrow the filter and however loud the noise. */
static void test_filtered_noise_is_clear(void **state)
{
	(void)state;
	float mag[ARDOP_BUSY_MAG_BINS];
	const float noise[] = {1e3f, 1e6f, 1e10f};
	for (size_t i = 0; i < sizeof(noise) / sizeof(noise[0]); i++) {
		fill_filtered(mag, noise[i]);
		assert_false(run(mag, 10));
	}
}

/* A signal inside the filter is still busy. */
static void test_signal_in_filter_is_busy(void **state)
{
	(void)state;
	float mag[ARDOP_BUSY_MAG_BINS];
	fill_filtered(mag, 1e6f);
	for (int i = 100; i < 108; i++)
		mag[i] = 1e9f;
	assert_true(run(mag, 10));
}

/* Quiet edges that aren't silent stay in: they may be the noise beside a
 * signal that takes up much of the channel. */
static void test_wide_signal_over_quiet_noise_is_busy(void **state)
{
	(void)state;
	float mag[ARDOP_BUSY_MAG_BINS];
	fill_filtered(mag, 1e6f);
	for (int i = 0; i < ARDOP_BUSY_MAG_BINS; i++)
		if (i < FILTER_LOW || i > FILTER_HIGH)
			mag[i] = 300.0f;
	assert_true(run(mag, 10));
}

int main(void)
{
	ardop_test_setup();
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(test_widest_search_covers_its_edge),
		cmocka_unit_test(test_filtered_noise_is_clear),
		cmocka_unit_test(test_signal_in_filter_is_busy),
		cmocka_unit_test(test_wide_signal_over_quiet_noise_is_busy),
	};
	return cmocka_run_group_tests(tests, NULL, NULL);
}
