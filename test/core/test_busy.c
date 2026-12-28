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

int main(void)
{
	ardop_test_setup();
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(test_widest_search_covers_its_edge),
	};
	return cmocka_run_group_tests(tests, NULL, NULL);
}
