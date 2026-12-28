/* SPDX-License-Identifier: MIT */
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdint.h>
#include <setjmp.h>
#include <string.h>
#include <cmocka.h>

#include "setup.h"
#include "valid_types.h"

#include "link/link.h"
#include "modem/modulate.h"
#include "modem/demodulate.h"
#include "codec/frame.h"
#include "codec/rs.h"
#include "codec/stationid.h"

/*
 * Two ardop_link instances wired to each other through the real
 * modulator and demodulator. One station's SEND_FRAME action is modulated to
 * samples, pushed through the other station's demodulator, and the resulting
 * FRAME_DECODED events are stepped into the other station's link -- exactly the
 * signal chain a radio would carry, but in-process and deterministic. A whole
 * session, from the call to the hang-up, is in test_loop.c.
 *
 * The demodulators run in receive-only (session-independent) mode, so a clean
 * two-station channel needs no session-key threading between link and demod.
 */

struct station {
	ardop_link link;
	ardop_demod demod;
	ardop_rs rs;
	uint8_t tx[4096];
};

static void station_init(struct station *s, const char *call, bool listening)
{
	assert_true(ardop_rs_init(&s->rs, kRSLens, NUM_RSLENS));

	ardop_link_init(&s->link);
	assert_int_equal(ardop_stationid_from_str(call, &s->link.mycall),
			 ARDOP_STATIONID_OK);
	s->link.bw_setting = ARDOP_ARQ_BW_2000_MAX;
	s->link.rs = &s->rs;
	s->link.tx_data = s->tx;
	s->link.tx_cap = sizeof(s->tx);
	s->link.listening = listening;

	build_valid_types();
	ardop_demod_init(&s->demod, 100, 5);
	s->demod.rs = &s->rs;
	s->demod.ft_ctx.valid_types = g_valid_types;
	s->demod.ft_ctx.valid_len = g_valid_len;
	s->demod.ft_ctx.rxo = true;
}

/* A shared elapsed-sample clock for both stations' demods. */
static uint64_t g_now = 1000000;

/*
 * Modulate one SEND_FRAME action and push it through @p rx's demodulator,
 * stepping @p rx's link with each decoded frame. Returns @p rx's resulting
 * actions. This is the "over the air" hop for one frame.
 */
static size_t hop(struct station *rx, const ardop_action *send,
		  ardop_action *out, size_t max_out)
{
	static int16_t buf[ARDOP_MOD_MAX_SAMPLES];
	ardop_mod mod;

	ardop_mod_init(&mod, 30);
	assert_true(ardop_mod_begin(&mod, send->frame_type, send->data,
				    send->data_len, send->leader_ms, buf,
				    ARDOP_MOD_MAX_SAMPLES));
	size_t nsamp = ardop_mod_pull(&mod, buf, ARDOP_MOD_MAX_SAMPLES);

	/* Trailing silence flushes the streaming demod's look-ahead. */
	size_t pad = nsamp + 4800;
	assert_true(pad <= ARDOP_MOD_MAX_SAMPLES);
	for (size_t i = nsamp; i < pad; i++)
		buf[i] = 0;

	size_t n_out = 0;
	for (size_t off = 0; off < pad; off += 1200) {
		size_t chunk = pad - off < 1200 ? pad - off : 1200;
		ardop_event evs[8];
		size_t ne = ardop_demod_push(&rx->demod, &buf[off], chunk,
					     g_now, evs, 8);
		g_now += chunk;
		for (size_t e = 0; e < ne; e++) {
			if (evs[e].kind == ARDOP_EV_LEADER_DETECTED)
				continue;
			ardop_link_input in = {0};
			in.kind = ARDOP_IN_RX;
			in.as.rx = evs[e];
			n_out += ardop_link_step(&rx->link, &in, g_now,
						 &out[n_out], max_out - n_out);
		}
	}
	return n_out;
}

/* Find the (single) SEND_FRAME in an action list, or NULL. */
static const ardop_action *find_send(const ardop_action *acts, size_t n)
{
	for (size_t i = 0; i < n; i++)
		if (acts[i].kind == ARDOP_ACT_SEND_FRAME)
			return &acts[i];
	return NULL;
}

/*
 * Run the four-message handshake so @p a is the connected ISS (with an empty
 * queue, so it has fallen to IDLE) and @p b is the connected IRS. Returns @p a's
 * last SEND_FRAME (the IDLE keep-alive).
 */
static const ardop_action *establish(struct station *a, struct station *b,
				     ardop_action *acts, size_t max)
{
	ardop_link_input cmd = {0};
	cmd.kind = ARDOP_IN_HOST;
	cmd.as.host.kind = ARDOP_CMD_CONNECT;
	assert_int_equal(ardop_stationid_from_str(b->link.mycall.str,
						  &cmd.as.host.target),
			 ARDOP_STATIONID_OK);
	cmd.as.host.bandwidth = ARDOP_ARQ_BW_UNDEFINED;
	size_t n = ardop_link_step(&a->link, &cmd, g_now, acts, max);
	const ardop_action *send = find_send(acts, n);

	n = hop(b, send, acts, max);          /* ConReq -> B: ConAck */
	send = find_send(acts, n);
	n = hop(a, send, acts, max);          /* ConAck -> A: ConAck */
	send = find_send(acts, n);
	n = hop(b, send, acts, max);          /* ConAck -> B: DataACK */
	send = find_send(acts, n);
	n = hop(a, send, acts, max);          /* DataACK -> A: IDLE (no data) */
	send = find_send(acts, n);

	assert_int_equal(a->link.state, ARDOP_LINK_IDLE);
	assert_int_equal(b->link.state, ARDOP_LINK_IRS_DATA);
	assert_non_null(send);
	assert_int_equal(send->frame_type, ARDOP_FT_IDLE);
	return send;
}

static ardop_link_input host_send_data(const uint8_t *data, size_t len)
{
	ardop_link_input in = {0};
	in.kind = ARDOP_IN_HOST;
	in.as.host.kind = ARDOP_CMD_SEND_DATA;
	in.as.host.data = data;
	in.as.host.data_len = len;
	return in;
}

enum { ROUNDS = 5, BLOCK = 800, REPLY = 18 };

/* What a station has handed to its host so far. */
struct inbox {
	uint8_t data[2 * ROUNDS * BLOCK];
	size_t len;
};

static void collect(struct inbox *in, const ardop_action *acts, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		if (acts[i].kind != ARDOP_ACT_DELIVER_DATA)
			continue;
		assert_true(in->len + acts[i].data_len <= sizeof in->data);
		memcpy(in->data + in->len, acts[i].data, acts[i].data_len);
		in->len += acts[i].data_len;
	}
}

/*
 * Nothing is lost across a turnover, and nothing arrives twice.
 *
 * A sends blocks of many data frames each, and B has a reply to every one, so
 * AutoBreak turns the link over again and again. What each host is given in the
 * end must be exactly what the other one queued.
 * A receiver tells a new frame from a repeat by its even/odd type alone, so if
 * the two ends fell out of step, data would vanish although it had been ACKed.
 */
static void test_loopback_turnover_loses_nothing(void **state)
{
	(void)state;

	static struct station a, b;
	station_init(&a, "N0AAA", false);
	station_init(&b, "N0BBB", true);

	ardop_action acts[16];
	const ardop_action *send = establish(&a, &b, acts, 16);

	a.link.auto_break = true;
	b.link.auto_break = true;

	/* What A sends, patterned so that a mis-ordered or repeated frame is
	 * visible and not merely a length mismatch. */
	static uint8_t payload[ROUNDS * BLOCK];
	for (size_t i = 0; i < sizeof payload; i++)
		payload[i] = (uint8_t)(i * 31u + (i >> 8) * 7u);
	static const uint8_t reply[REPLY + 1] = "roger, sending now";

	/* Follow the single frame in flight, whichever way it is going, and
	 * collect everything either station hands to its host. */
	static struct inbox at_a;
	static struct inbox at_b;
	size_t blocks = 0;
	size_t replies = 0;
	int turnovers = 0;
	struct station *rx = &b;

	for (int hops = 0; hops < 2000 && send; hops++) {
		/* A's host has the next block once the last one was answered.
		 * B's has a reply in the middle of each block, so A goes idle
		 * with B wanting the link, and the other way round. */
		ardop_action queued[4];
		if (blocks < ROUNDS && at_a.len == blocks * REPLY) {
			ardop_link_input in = host_send_data(
				payload + blocks++ * BLOCK, BLOCK);
			(void)ardop_link_step(&a.link, &in, g_now, queued, 4);
		}
		if (replies < blocks && at_b.len > replies * BLOCK) {
			ardop_link_input in = host_send_data(reply, REPLY);
			(void)ardop_link_step(&b.link, &in, g_now, queued, 4);
			replies++;
		}

		size_t n = hop(rx, send, acts, 16);
		collect(rx == &b ? &at_b : &at_a, acts, n);

		send = find_send(acts, n);
		turnovers += send && send->frame_type == ARDOP_FT_BREAK;
		rx = (rx == &a) ? &b : &a;

		if (at_a.len >= ROUNDS * REPLY && a.link.tx_len == 0
		    && b.link.tx_len == 0)
			break;
	}

	assert_int_equal(at_b.len, sizeof payload);
	assert_memory_equal(at_b.data, payload, sizeof payload);
	assert_int_equal(at_a.len, ROUNDS * REPLY);
	for (size_t i = 0; i < ROUNDS; i++)
		assert_memory_equal(at_a.data + i * REPLY, reply, REPLY);
	/* The link did go back and forth every time. */
	assert_int_equal(turnovers, 2 * ROUNDS - 1);
}

int main(void)
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(test_loopback_turnover_loses_nothing),
	};
	return cmocka_run_group_tests(tests, NULL, NULL);
}
