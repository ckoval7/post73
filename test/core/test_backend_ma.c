/* SPDX-License-Identifier: MIT */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <setjmp.h>
#include <string.h>
#include <cmocka.h>

#include "setup.h"

#include "shell/backend_ma.h"
#include "shell/loop.h"
#include "shell/platform.h"
#include "shell/sys.h"

/*
 * The miniaudio backend, driven against miniaudio's synthetic null device.
 *
 * The null device runs a real device thread on a synthesised clock and calls the
 * same callbacks the real backends do, so the rings, both resamplers, the order
 * of draining and unkeying, and the fault latch all run with no sound card and no
 * radio, on Linux and Windows alike.
 */

static ardop_ma_backend *open_null_at(ardop_platform_ops *ops, unsigned in,
				      unsigned out)
{
	ardop_ma_config cfg;
	memset(&cfg, 0, sizeof(cfg));
	cfg.use_null_device = true;
	cfg.capture_rate = in;
	cfg.playback_rate = out;
	return ardop_backend_ma_open(&cfg, ops);
}

static ardop_ma_backend *open_null(ardop_platform_ops *ops)
{
	return open_null_at(ops, 0, 0);
}

/*
 * The end of a transmission is not cut off. `write_audio` returns once samples
 * are queued, not when they have been played, and the interpolator holds a few
 * more. All of it must have reached the device before PTT drops.
 */
static void tail_is_not_cut_at(unsigned rate)
{
	ardop_platform_ops ops;
	ardop_ma_backend *b = open_null_at(&ops, 0, rate);
	assert_non_null(b);
	assert_int_equal(ardop_backend_ma_playback_rate(b), rate);

	/* A burst long enough that it cannot fit in the device buffer, so the
	 * drain genuinely has to wait for the device to consume it. */
	enum { BURST = 12000 };   /* one second at the modem rate */
	static int16_t tone[BURST];
	for (size_t i = 0; i < BURST; i++)
		tone[i] = (int16_t)((i % 240) * 100 - 12000);

	uint64_t began = ardop_mono_ms();
	ops.set_ptt(ops.ctx, true);
	ops.write_audio(ops.ctx, tone, BURST);
	ops.set_ptt(ops.ctx, false);
	uint64_t took = ardop_mono_ms() - began;

	uint64_t written = ardop_backend_ma_written(b);
	uint64_t played = ardop_backend_ma_played_at_unkey(b);
	assert_int_equal(written, BURST);

	/* One second in is one second out at the device's rate, plus the
	 * interpolator's group delay of 12 modem samples, and nothing more. */
	assert_int_equal(played, rate + (12u * rate + 11999u) / 12000u);

	/* The radio is keyed for that second and a changeover, not longer. */
	assert_true(took >= 900 && took < 1500);

	/* And no fault along the way: a drain that timed out would latch
	 * PLAYBACK_LOST and reach the same sample count by giving up. */
	assert_int_equal(ardop_backend_ma_fault(b), ARDOP_FAULT_NONE);

	ardop_backend_ma_close(b);
}

static void test_transmission_tail_is_not_cut(void **state)
{
	(void)state;
	tail_is_not_cut_at(48000);
	tail_is_not_cut_at(44100);
}

/*
 * The station does not decode its own signal. What the sound card records during
 * a transmission is dropped, and receiving starts with live audio.
 */
static void test_capture_is_discarded_during_transmit(void **state)
{
	(void)state;
	ardop_platform_ops ops;
	ardop_ma_backend *b = open_null(&ops);
	assert_non_null(b);

	enum { BURST = 6000 };   /* Half a second. */
	static int16_t tone[BURST];
	memset(tone, 0x11, sizeof(tone));

	ops.set_ptt(ops.ctx, true);
	ops.write_audio(ops.ctx, tone, BURST);
	ops.set_ptt(ops.ctx, false);

	/* The capture callback ran throughout and dropped what it was given. */
	assert_true(ardop_backend_ma_capture_dropped(b) > 0);

	/* So a quarter of a second of audio takes about that long to arrive. If
	 * the transmission had been kept, it would be there at once. */
	static int16_t in[ARDOP_LOOP_BLOCK];
	uint64_t began = ardop_mono_ms();
	size_t total = 0;
	while (total < 3000) {
		size_t n = ops.read_audio(ops.ctx, in, ARDOP_LOOP_BLOCK);
		assert_true(n > 0 && n <= ARDOP_LOOP_BLOCK);
		total += n;
	}
	assert_true(ardop_mono_ms() - began > 125);

	ardop_backend_ma_close(b);
}

/*
 * Any device rate opens, the two directions may differ, and modem time passes at
 * the speed of device time whatever the rate.
 */
static void test_any_rate_keeps_time(void **state)
{
	(void)state;
	static const struct { unsigned in, out; } cases[] = {
		{48000, 48000}, {44100, 44100}, {44100, 48000}, {48000, 44100},
		{8000, 192000},
	};
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
		ardop_platform_ops ops;
		ardop_ma_backend *b = open_null_at(&ops, cases[i].in,
						   cases[i].out);
		assert_non_null(b);
		assert_int_equal(ardop_backend_ma_capture_rate(b),
				 cases[i].in);
		assert_int_equal(ardop_backend_ma_playback_rate(b),
				 cases[i].out);

		static int16_t in[ARDOP_LOOP_BLOCK];
		(void)ops.read_audio(ops.ctx, in, ARDOP_LOOP_BLOCK);
		uint64_t began = ardop_mono_ms();
		size_t total = 0;
		while (total < 12000) {
			size_t n = ops.read_audio(ops.ctx, in, ARDOP_LOOP_BLOCK);
			assert_true(n > 0 && n <= ARDOP_LOOP_BLOCK);
			total += n;
		}
		uint64_t took = ardop_mono_ms() - began;
		assert_true(took > 850 && took < 1300);
		assert_int_equal(ardop_backend_ma_fault(b), ARDOP_FAULT_NONE);
		ardop_backend_ma_close(b);
	}
}

/* A rate our resampler does not take still opens. */
static void test_odd_rate_is_converted(void **state)
{
	(void)state;
	ardop_platform_ops ops;
	ardop_ma_backend *b = open_null_at(&ops, 47999, 47999);
	assert_non_null(b);
	assert_int_equal(ardop_backend_ma_capture_rate(b), 48000);
	assert_int_equal(ardop_backend_ma_playback_rate(b), 48000);
	ardop_backend_ma_close(b);
}

/*
 * A capture device that stops delivering must surface as a fault, and must do it
 * within a bounded time rather than hanging the modem thread forever with no way
 * to tell the operator.
 *
 * Stopping the device stops its callback, as unplugging it does.
 *
 * Timed with a monotonic clock, so a hang fails the test instead of hanging the
 * suite: that bound *is* the property under test.
 */
static void test_capture_loss_faults(void **state)
{
	(void)state;
	ardop_platform_ops ops;
	ardop_ma_backend *b = open_null(&ops);
	assert_non_null(b);
	assert_int_equal(ardop_backend_ma_fault(b), ARDOP_FAULT_NONE);

	ardop_backend_ma_stall_capture(b);

	int16_t buf[ARDOP_LOOP_BLOCK];
	uint64_t began = ardop_mono_ms();
	size_t got = ops.read_audio(ops.ctx, buf, ARDOP_LOOP_BLOCK);
	uint64_t took = ardop_mono_ms() - began;

	assert_int_equal(got, 0);
	assert_int_equal(ardop_backend_ma_fault(b), ARDOP_FAULT_CAPTURE_LOST);

	/* Roughly one watchdog period, generously bounded for a loaded CI host. */
	assert_true(took < 4000);

	/* First fault wins: it is the one with the explanation. A later playback
	 * failure must not overwrite the reason the operator is being shown. */
	ardop_backend_ma_stall_capture(b);
	(void)ops.read_audio(ops.ctx, buf, ARDOP_LOOP_BLOCK);
	assert_int_equal(ardop_backend_ma_fault(b), ARDOP_FAULT_CAPTURE_LOST);

	ardop_backend_ma_close(b);
}

/*
 * If the playback device goes away during a transmission, the radio is still
 * unkeyed within a bounded time, although the audio can no longer be played out.
 */
static void test_playback_loss_does_not_hang_unkey(void **state)
{
	(void)state;
	ardop_platform_ops ops;
	ardop_ma_backend *b = open_null(&ops);
	assert_non_null(b);

	ops.set_ptt(ops.ctx, true);
	ardop_backend_ma_stall_playback(b);

	/* Fill the ring to capacity and past it: write_audio's own bounded
	 * wait-for-space gives up once the device stops draining, latching
	 * PLAYBACK_LOST and leaving the ring as full as it will ever get --
	 * exactly the state a live, ongoing transmission was in when its
	 * device disappeared. */
	enum { BURST = 60000 };   /* 5 s at the modem rate: more than any
				    * plausible one-second device ring. */
	static int16_t tone[BURST];
	for (size_t i = 0; i < BURST; i++)
		tone[i] = (int16_t)((i % 240) * 100 - 12000);
	ops.write_audio(ops.ctx, tone, BURST);
	assert_int_equal(ardop_backend_ma_fault(b), ARDOP_FAULT_PLAYBACK_LOST);

	uint64_t began = ardop_mono_ms();
	ops.set_ptt(ops.ctx, false);
	uint64_t took = ardop_mono_ms() - began;

	assert_true(took < 6000);
	assert_int_equal(ardop_backend_ma_fault(b), ARDOP_FAULT_PLAYBACK_LOST);

	ardop_backend_ma_close(b);
}

/*
 * Listening beside another modem opens nothing to send with, and hears as well
 * as ever.
 */
static void test_capture_only_cannot_send(void **state)
{
	(void)state;
	const ardop_ma_config cfg = {.use_null_device = true, .capture_only = true};
	ardop_platform_ops ops;
	ardop_ma_backend *b = ardop_backend_ma_open(&cfg, &ops);
	assert_non_null(b);
	assert_null(ops.write_audio);
	assert_null(ops.set_ptt);
	assert_int_equal(ardop_backend_ma_playback_rate(b), 0);

	static int16_t in[ARDOP_LOOP_BLOCK];
	size_t total = 0;
	while (total < 3000) {
		size_t n = ops.read_audio(ops.ctx, in, ARDOP_LOOP_BLOCK);
		assert_true(n > 0);
		total += n;
	}
	assert_int_equal(ardop_backend_ma_fault(b), ARDOP_FAULT_NONE);
	ardop_backend_ma_close(b);
}

int main(void)
{
	ardop_test_setup();
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(test_transmission_tail_is_not_cut),
		cmocka_unit_test(test_capture_is_discarded_during_transmit),
		cmocka_unit_test(test_capture_loss_faults),
		cmocka_unit_test(test_playback_loss_does_not_hang_unkey),
		cmocka_unit_test(test_any_rate_keeps_time),
		cmocka_unit_test(test_odd_rate_is_converted),
		cmocka_unit_test(test_capture_only_cannot_send),
	};
	return cmocka_run_group_tests(tests, NULL, NULL);
}
