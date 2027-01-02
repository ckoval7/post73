/* SPDX-License-Identifier: MIT */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <setjmp.h>
#include <string.h>
#include <cmocka.h>

#include "setup.h"

#include "shell/runtime.h"
#include "codec/frame.h"
#include "codec/stationid.h"

/*
 * The runtime: demodulator, link and modulator together, driven only through its
 * public API. Stations are wired through a sample channel, so one's transmit
 * samples are the other's captured ones. test_loop.c holds an ordinary session
 * from call to hang-up; what is here is the rest.
 */

static const int kRSLens[] = {2, 4, 8, 16, 32, 36, 50, 64};
#define NUM_RSLENS ((int)(sizeof kRSLens / sizeof kRSLens[0]))

struct capture {
	char host[128];      /* last NOTIFY_HOST message. */
	uint8_t data[1024];  /* last DELIVER_DATA payload. */
	size_t data_len;
	bool ptt;
	int ptt_edges;       /* count of key/unkey transitions. */
	uint8_t acc[4096];   /* all DELIVER_DATA payloads concatenated. */
	size_t acc_len;
	int frames;          /* number of DELIVER_DATA callbacks. */
	bool busy;           /* last ARDOP_OBS_BUSY state. */
	int busy_changes;    /* number of busy transitions. */
};

static void observe(void *ctx, const ardop_obs *o)
{
	struct capture *c = ctx;
	switch (o->kind) {
	case ARDOP_OBS_HOST_MSG:
		snprintf(c->host, sizeof(c->host), "%s", o->text);
		break;
	case ARDOP_OBS_RX_DATA: {
		size_t n = o->data_len;
		if (n > sizeof(c->data))
			n = sizeof(c->data);
		memcpy(c->data, o->data, n);
		c->data_len = n;
		c->frames++;
		if (c->acc_len + n <= sizeof(c->acc)) {
			memcpy(c->acc + c->acc_len, o->data, n);
			c->acc_len += n;
		}
		break;
	}
	case ARDOP_OBS_PTT:
		c->ptt = o->key;
		c->ptt_edges++;
		break;
	case ARDOP_OBS_BUSY:
		c->busy = o->busy;
		c->busy_changes++;
		break;
	default:
		break;
	}
}

static uint64_t g_now = 1000000;

static void setup(ardop_runtime *rt, struct capture *cap, const char *call,
		  bool listening)
{
	assert_true(ardop_runtime_init(rt, kRSLens, NUM_RSLENS));
	assert_int_equal(ardop_stationid_from_str(call, &rt->link.mycall),
			 ARDOP_STATIONID_OK);
	rt->link.bw_setting = ARDOP_ARQ_BW_2000_MAX;
	rt->link.listening = listening;
	memset(cap, 0, sizeof(*cap));
	ardop_runtime_observe(rt, observe, cap);
}

/* Carry @p tx's in-progress transmission to @p rx: drain transmit samples and
 * feed them in, then a little trailing silence to flush the receiver. */
static void carry(ardop_runtime *tx, ardop_runtime *rx)
{
	int16_t buf[1200];
	while (ardop_runtime_tx_active(tx)) {
		size_t n = ardop_runtime_pull_tx(tx, buf, 1200);
		if (n == 0)
			break;
		ardop_runtime_rx(rx, buf, n, g_now);
		g_now += n;
	}
	memset(buf, 0, sizeof(buf));
	for (int i = 0; i < 5; i++) {
		ardop_runtime_rx(rx, buf, 1200, g_now);
		g_now += 1200;
	}
}

static ardop_host_cmd cmd_connect(const char *target)
{
	ardop_host_cmd c = {0};
	c.kind = ARDOP_CMD_CONNECT;
	assert_int_equal(ardop_stationid_from_str(target, &c.target),
			 ARDOP_STATIONID_OK);
	c.bandwidth = ARDOP_ARQ_BW_UNDEFINED;
	return c;
}

/* What a third, idle station reports about the frequency. */
struct heard {
	int named, inside, ended;
	char from[16], to[16];
	uint8_t session;
};

static void hear(void *ctx, const ardop_telemetry *t)
{
	struct heard *h = ctx;
	if (t->kind != ARDOP_TLM_HEARD)
		return;
	if (t->from[0] != '\0') {
		h->named++;
		snprintf(h->from, sizeof(h->from), "%s", t->from);
		snprintf(h->to, sizeof(h->to), "%s", t->to);
		h->session = t->session;
	} else {
		assert_int_equal(t->session, h->session);
		h->inside++;
		h->ended += t->frame_type == ARDOP_FT_DISC;
	}
}

/* Whoever is transmitting carries to the other, alternating, until neither has
 * anything to send. C is in earshot of both and never answers. */
static void run_near(ardop_runtime *a, ardop_runtime *b, ardop_runtime *c)
{
	for (int i = 0; i < 24; i++) {
		ardop_runtime *tx = ardop_runtime_tx_active(a) ? a : b;
		ardop_runtime *rx = tx == a ? b : a;
		int16_t buf[1200];
		if (!ardop_runtime_tx_active(tx))
			break;
		while (ardop_runtime_tx_active(tx)) {
			size_t n = ardop_runtime_pull_tx(tx, buf, 1200);
			if (n == 0)
				break;
			ardop_runtime_rx(rx, buf, n, g_now);
			ardop_runtime_rx(c, buf, n, g_now);
			g_now += n;
		}
		memset(buf, 0, sizeof(buf));
		for (int k = 0; k < 5; k++) {
			ardop_runtime_rx(rx, buf, 1200, g_now);
			ardop_runtime_rx(c, buf, 1200, g_now);
			g_now += 1200;
		}
		assert_false(ardop_runtime_tx_active(c));
	}
}

/*
 * A and B hold a session within earshot of C, which is idle. C reports them and
 * never transmits. And B, in its session, ignores a DISC that belongs to another
 * one.
 */
static void test_runtime_other_peoples_sessions(void **state)
{
	(void)state;

	static ardop_runtime a, b, c;
	struct capture ca, cb, cc;
	struct heard h = {0};
	setup(&a, &ca, "N0AAA", false);
	setup(&b, &cb, "N0BBB", true);
	setup(&c, &cc, "N0CCC", true);
	ardop_runtime_set_telemetry(&c, hear, &h);

	ardop_host_cmd call = cmd_connect("N0BBB");
	ardop_runtime_host(&a, &call, g_now);
	run_near(&a, &b, &c);
	assert_int_equal(b.link.state, ARDOP_LINK_IRS_DATA);
	assert_int_equal(h.named, 1);
	assert_string_equal(h.from, "N0AAA");
	assert_string_equal(h.to, "N0BBB");

	/* B is given another session, so that A's DISC is somebody else's. */
	b.link.session_id ^= 0x55;
	ardop_host_cmd dc = {.kind = ARDOP_CMD_DISCONNECT};
	ardop_runtime_host(&a, &dc, g_now);
	g_now += ARDOP_MS_TO_SAMPLES(2100);
	ardop_runtime_timer(&a, g_now);
	assert_true(ardop_runtime_tx_active(&a));
	carry(&a, &b);
	assert_int_equal(b.link.state, ARDOP_LINK_IRS_DATA);
	assert_false(ardop_runtime_tx_active(&b));

	/* And its own again. A repeats the DISC. */
	b.link.session_id ^= 0x55;
	g_now += ARDOP_MS_TO_SAMPLES(2100);
	ardop_runtime_timer(&a, g_now);
	run_near(&a, &b, &c);
	assert_int_equal(b.link.state, ARDOP_LINK_DISC);

	/* A ended the session, so it identifies, and then lets go of the key. */
	assert_int_equal(h.named, 2);
	assert_string_equal(h.from, "N0AAA");
	assert_false(ca.ptt);
	assert_true(h.inside > 4);
	assert_int_equal(h.ended, 1);
	assert_int_equal(cc.ptt_edges, 0);
	assert_int_equal(cc.frames, 0);
}

/* Put B in FEC mode, fill the payload, and have A broadcast it as 0x40 frames
 * (4PSK.200.100: four constellation clusters). */
static void fec_send(ardop_runtime *a, ardop_runtime *b, uint8_t *payload,
		     size_t len)
{
	ardop_host_cmd bm = {0};
	bm.kind = ARDOP_CMD_SET_MODE;
	bm.arg = ARDOP_MODE_FEC;
	ardop_runtime_host(b, &bm, g_now);

	for (size_t i = 0; i < len; i++)
		payload[i] = (uint8_t)(0x20 + (i % 90));

	ardop_host_cmd sd = {0};
	sd.kind = ARDOP_CMD_SEND_DATA;
	sd.data = payload;
	sd.data_len = len;
	ardop_runtime_host(a, &sd, g_now);

	ardop_host_cmd fs = {0};
	fs.kind = ARDOP_CMD_FEC_SEND;
	fs.arg = 0x40;
	ardop_runtime_host(a, &fs, g_now);
}

/*
 * A FEC broadcast driven through the runtime: A queues a payload larger than one
 * frame, then FECSENDs it as a sequence of 4PSK.200.100.E (0x40) frames. There is
 * no ARQ handshake and no return path -- B is only listening, in FEC mode -- so
 * the frames flow back-to-back on a single PTT key, and B reassembles the whole
 * payload from the delivered frames.
 */
static void test_runtime_fec_broadcast(void **state)
{
	(void)state;

	static ardop_runtime a, b;
	struct capture ca, cb;
	setup(&a, &ca, "N0AAA", false);
	setup(&b, &cb, "N0BBB", true);

	/* A payload spanning three 0x40 frames (capacity 64 bytes each). */
	uint8_t payload[150];
	fec_send(&a, &b, payload, sizeof(payload));
	assert_true(ardop_runtime_tx_active(&a));   /* first FEC frame. */

	/* Carry the whole broadcast to B; the frames run on one PTT key. */
	carry(&a, &b);

	/* B reassembled the full payload from three frames; A finished and
	 * returned to DISC (still in FEC mode), keying PTT exactly once. */
	assert_int_equal(cb.frames, 3);
	assert_int_equal(cb.acc_len, sizeof(payload));
	assert_memory_equal(cb.acc, payload, sizeof(payload));
	assert_int_equal(a.link.state, ARDOP_LINK_DISC);
	assert_int_equal(a.link.mode, ARDOP_MODE_FEC);
	assert_false(a.tx_active);
	assert_false(ca.ptt);
	assert_int_equal(ca.ptt_edges, 2);   /* one key, one unkey. */
}

/*
 * The channel-busy detector, wired through the runtime: a strong in-band tone
 * fed while idle (DISC) trips ARDOP_OBS_BUSY, and silence afterwards clears it
 * (after the detector's 5 s hold). Exercises the busy front end (window, FFT,
 * spectrum, detector) and the runtime's 1024-sample windowing.
 */
static void test_runtime_busy(void **state)
{
	(void)state;

	static ardop_runtime rt;
	struct capture cap;
	setup(&rt, &cap, "N0AAA", true);

	int16_t buf[1024];
	uint64_t t = 0;

	/* ~1.5 s of a loud 1500 Hz tone: the channel looks occupied. */
	for (int w = 0; w < 18; w++) {
		for (int i = 0; i < 1024; i++) {
			double s = 12000.0 * sin(2.0 * 3.14159265 * 1500.0
						 * (w * 1024 + i) / 12000.0);
			buf[i] = (int16_t)s;
		}
		ardop_runtime_rx(&rt, buf, 1024, t);
		t += 1024;
	}
	assert_true(cap.busy);
	assert_true(rt.busy_state);

	/* ~7 s of near-silence: past the 5 s hold, busy clears. */
	memset(buf, 0, sizeof(buf));
	for (int w = 0; w < 84; w++) {
		ardop_runtime_rx(&rt, buf, 1024, t);
		t += 1024;
	}
	assert_false(cap.busy);
	assert_true(cap.busy_changes >= 2);   /* at least one set and one clear. */
}

/* Puts a connect request at -2 dB in 3 kHz, in the noise of hear_weakly(). */
#define WEAK_LEVEL 0.047

/* Noise of the given RMS, the same on every run. */
static double noise(double rms)
{
	static uint32_t r = 1;
	double sum = 0;
	for (int i = 0; i < 12; i++) {
		r = r * 1664525u + 1013904223u;
		sum += (double)r / 4294967296.0;
	}
	return rms * (sum - 6.0);
}

/* @p rx hears @p seconds of a steady signal @p width Hz wide, centred on
 * 1500 Hz, in noise. Each of its tones is at @p level. */
static void hear_steady(ardop_runtime *rx, int width, double level, int seconds)
{
	int16_t buf[1200];
	for (int i = 0; i < seconds * 10; i++) {
		for (int k = 0; k < 1200; k++) {
			double t = (double)(i * 1200 + k) / 12000.0;
			double v = noise(1400);
			for (int f = -width / 2; f <= width / 2; f += 10)
				v += level * sin(2 * 3.14159265 * (1500 + f) * t
						 + 0.01 * f * f);
			buf[k] = (int16_t)fmax(-32000, fmin(32000, v));
		}
		ardop_runtime_rx(rx, buf, 1200, g_now);
		g_now += 1200;
	}
}

/* A signal of another mode, as wide as the bandwidth that is set, is busy. */
static void test_runtime_signal_as_wide_as_arqbw_is_busy(void **state)
{
	(void)state;

	static ardop_runtime rt;
	struct capture cap;
	setup(&rt, &cap, "N0AAA", true);
	rt.link.bw_setting = ARDOP_ARQ_BW_500_MAX;

	hear_steady(&rt, 500, 0, 3);
	assert_false(cap.busy);
	hear_steady(&rt, 500, 1100, 3);
	assert_true(cap.busy);
}

/* @p rx hears @p tx at @p level of full scale for @p seconds, in noise. */
static void hear_weakly(ardop_runtime *tx, ardop_runtime *rx, double level,
			int seconds)
{
	int16_t buf[1200];
	for (int i = 0; i < seconds * 10; i++) {
		memset(buf, 0, sizeof(buf));
		if (ardop_runtime_tx_active(tx))
			(void)ardop_runtime_pull_tx(tx, buf, 1200);
		for (int k = 0; k < 1200; k++)
			buf[k] = (int16_t)(level * buf[k] + noise(1400));
		ardop_runtime_rx(rx, buf, 1200, g_now);
		g_now += 1200;
	}
}

/*
 * A station calling another one makes the channel busy even when it is too weak
 * to stand out of the noise (about -2 dB in 3 kHz). Busy lasts from one connect
 * request to the next, and ends after the last.
 */
static void test_runtime_weak_frame_is_busy(void **state)
{
	(void)state;

	static ardop_runtime a, c;
	struct capture ca, cc;
	setup(&a, &ca, "N0AAA", false);
	setup(&c, &cc, "N0CCC", true);
	a.link.bw_setting = ARDOP_ARQ_BW_500_MAX;
	c.link.bw_setting = ARDOP_ARQ_BW_500_MAX;

	/* Nobody there: not busy. */
	hear_weakly(&a, &c, 0, 10);
	assert_int_equal(cc.busy_changes, 0);

	for (int i = 0; i < 2; i++) {
		ardop_host_cmd call = cmd_connect("N0BBB");
		ardop_runtime_host(&a, &call, g_now);
		hear_weakly(&a, &c, WEAK_LEVEL, 4);
		assert_string_equal(cc.host, "CANCELPENDING");
		assert_true(cc.busy);
		ardop_host_cmd stop = {.kind = ARDOP_CMD_ABORT};
		ardop_runtime_host(&a, &stop, g_now);
	}
	assert_int_equal(cc.busy_changes, 1);

	hear_weakly(&a, &c, 0, 7);
	assert_false(cc.busy);
	assert_int_equal(cc.busy_changes, 2);

	/* BUSYDET 0 turns it all off. */
	c.busy_det = 0;
	ardop_host_cmd call = cmd_connect("N0BBB");
	ardop_runtime_host(&a, &call, g_now);
	hear_weakly(&a, &c, WEAK_LEVEL, 4);
	assert_int_equal(cc.busy_changes, 2);
}

/* --- telemetry ------------------------------------------------------------ */

struct tlm_capture {
	int spectrum;
	int constellation;
	int status;
	int audio;
	float last_peak_bin_power;
	int peak_bin;
	uint8_t con_frame_type;
	uint8_t con_mod;
	uint16_t con_points;
	int quadrant[4];   /* constellation points per pi/2 sector. */
	int16_t last_sn;
};

static void tlm_observe(void *ctx, const ardop_telemetry *t)
{
	struct tlm_capture *c = ctx;

	switch (t->kind) {
	case ARDOP_TLM_SPECTRUM: {
		c->spectrum++;
		/* Remember the strongest bin of the loudest row seen. */
		for (int i = 0; i < ARDOP_SPECTRUM_BINS; i++) {
			if (t->mag[i] > c->last_peak_bin_power) {
				c->last_peak_bin_power = t->mag[i];
				c->peak_bin = i;
			}
		}
		break;
	}
	case ARDOP_TLM_CONSTELLATION:
		c->constellation++;
		c->con_frame_type = t->frame_type;
		c->con_mod = t->modulation;
		c->con_points = t->n_points;
		for (uint16_t i = 0; i < t->n_points; i++) {
			/* Fold the differential phase into one of four
			 * quadrants, as the 4PSK slicer does. */
			double a = (double)t->phase_mrad[i] / 1000.0;
			while (a < 0.0)
				a += 2.0 * M_PI;
			int q = (int)(a / (M_PI / 2.0)) & 3;
			c->quadrant[q]++;
		}
		break;
	case ARDOP_TLM_STATUS:
		c->status++;
		c->last_sn = t->sn;
		break;
	case ARDOP_TLM_AUDIO:
		c->audio++;
		break;
	default:
		break;
	}
}

/*
 * Telemetry carries what a display needs, from real modulated audio.
 *
 * The constellation is the interesting assertion: the points are the
 * *differential phases the decoder slices*, so for a clean 4PSK frame they must
 * land in the four quadrants rather than scatter. If the scaling or the units
 * were wrong they would smear, and a display would show noise for a perfect
 * signal.
 */
static void test_runtime_telemetry(void **state)
{
	(void)state;

	static ardop_runtime a, b;
	struct capture ca, cb;
	static struct tlm_capture tc;

	setup(&a, &ca, "N0AAA", false);
	setup(&b, &cb, "N0BBB", true);
	memset(&tc, 0, sizeof(tc));
	ardop_runtime_set_telemetry(&b, tlm_observe, &tc);

	uint8_t payload[150];
	fec_send(&a, &b, payload, sizeof(payload));
	carry(&a, &b);

	/* The payload arrived, so the audio really was decoded. */
	assert_int_equal(cb.acc_len, sizeof(payload));

	/* A spectrum row per 1024 captured samples, ungated by link state. */
	assert_true(tc.spectrum > 0);
	/* 4PSK.200.100 is a single carrier centred on 1500 Hz. The strongest
	 * bin must land there (bin 256 of the transform, 206 of the slice),
	 * which is what proves the row is a real spectrum and not zeroes. */
	int centre = 256 - ARDOP_SPECTRUM_FIRST_BIN;
	assert_true(tc.peak_bin > centre - 24 && tc.peak_bin < centre + 24);

	/* One constellation per decoded frame (three frames of payload). */
	assert_int_equal(tc.constellation, cb.frames);
	assert_int_equal(tc.con_frame_type, 0x40);
	assert_int_equal(tc.con_mod, ARDOP_MOD_4PSK);
	assert_true(tc.con_points > 0);

	/* Every quadrant used, and none holding a wild share: a clean 4PSK
	 * frame slices into four roughly equal clusters. */
	int total = 0;
	for (int q = 0; q < 4; q++) {
		assert_true(tc.quadrant[q] > 0);
		total += tc.quadrant[q];
	}
	for (int q = 0; q < 4; q++)
		assert_true(tc.quadrant[q] < total * 3 / 4);

	/* The status mirror ran and carried this frame's S/N. */
	assert_true(tc.status > 0);
	assert_true(tc.last_sn > 0);
}

int main(void)
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(test_runtime_other_peoples_sessions),
		cmocka_unit_test(test_runtime_fec_broadcast),
		cmocka_unit_test(test_runtime_busy),
		cmocka_unit_test(test_runtime_weak_frame_is_busy),
		cmocka_unit_test(test_runtime_signal_as_wide_as_arqbw_is_busy),
		cmocka_unit_test(test_runtime_telemetry),
	};
	return cmocka_run_group_tests(tests, NULL, NULL);
}
