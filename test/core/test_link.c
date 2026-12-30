/* SPDX-License-Identifier: MIT */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <string.h>
#include <cmocka.h>

#include "setup.h"

#include "link/link.h"
#include "codec/frame.h"
#include "codec/rs.h"
#include "codec/stationid.h"
#include "codec/locator.h"
#include "link/quality.h"
#include "link/session.h"

static const int kRSLens[] = {2, 4, 8, 16, 32, 36, 50, 64};
static ardop_rs g_rs;

/*
 * The FSM is proven by scripted input -> action sequences, not by bit-equivalence
 * to ProcessRcvdARQFrame (which is inseparable from ~120 globals). This is the
 * proof method analysis/10 sec.9 step 3a defines for the link. Each test feeds a
 * hand-built input and asserts the emitted actions and resulting state.
 */

static ardop_link_input rx_frame(uint8_t frame_type)
{
	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = frame_type;
	return in;
}

/* Find the first action of a kind; returns NULL if absent. */
static const ardop_action *find_action(const ardop_action *acts, size_t n,
				       ardop_action_kind kind)
{
	for (size_t i = 0; i < n; i++)
		if (acts[i].kind == kind)
			return &acts[i];
	return NULL;
}

/*
 * DISC + a decoded DISCFRAME (a straggler from a previous session): answer END
 * carrying the *previous* session id, arm the closing-ID timer 3 s out, and
 * stay in DISC. Mirrors ProcessRcvdARQFrame's DISC/DISCFRAME arm (rule 1.5).
 */
static void test_disc_discframe_sends_end(void **state)
{
	(void)state;

	ardop_link l;
	ardop_link_init(&l);
	l.last_session_id = 0x5A;

	uint64_t now = 1000000;
	ardop_action acts[8];
	ardop_link_input in = rx_frame(ARDOP_FT_DISC);
	size_t n = ardop_link_step(&l, &in, now, acts, 8);

	const ardop_action *send = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(send);
	assert_int_equal(send->frame_type, ARDOP_FT_END);
	assert_int_equal(send->data_len, 2);
	assert_int_equal(send->data[0], ARDOP_FT_END);
	assert_int_equal(send->data[1], ARDOP_FT_END ^ 0x5A);
	assert_int_equal(send->leader_ms, l.leader_ms);

	const ardop_action *timer = find_action(acts, n, ARDOP_ACT_SET_TIMER);
	assert_non_null(timer);
	/* 3000 ms at 12 kHz = 36000 samples. */
	assert_int_equal(timer->deadline, now + 36000);

	/* Stays disconnected. */
	assert_int_equal(l.state, ARDOP_LINK_DISC);
}

/* Disconnected: a frame that isn't about us, or didn't decode, is ignored. */
static void test_disc_ignores_other_frames(void **state)
{
	(void)state;

	ardop_link_input idle = rx_frame(ARDOP_FT_IDLE);
	ardop_link_input bad = rx_frame(ARDOP_FT_DISC);
	bad.as.rx.kind = ARDOP_EV_FRAME_BAD;

	const ardop_link_input *in[] = {&idle, &bad};
	for (size_t i = 0; i < 2; i++) {
		ardop_link l;
		ardop_link_init(&l);
		ardop_action acts[8];
		assert_int_equal(ardop_link_step(&l, in[i], 500000, acts, 8), 0);
		assert_int_equal(l.state, ARDOP_LINK_DISC);
	}
}

/* Build a ConReq payload: caller and target station IDs, six wire bytes each. */
static void build_conreq(const char *caller, const char *target, uint8_t *out)
{
	ardop_stationid c, t;
	assert_int_equal(ardop_stationid_from_str(caller, &c),
			 ARDOP_STATIONID_OK);
	assert_int_equal(ardop_stationid_from_str(target, &t),
			 ARDOP_STATIONID_OK);
	assert_true(ardop_stationid_to_buffer(&c, out));
	assert_true(ardop_stationid_to_buffer(&t, out + ARDOP_PACKED6_SIZE));
}

/* A link listening as N0CALL, 2000 Hz max, ARQ. */
static void setup_listening(ardop_link *l)
{
	ardop_link_init(l);
	assert_int_equal(ardop_stationid_from_str("N0CALL", &l->mycall),
			 ARDOP_STATIONID_OK);
	l->bw_setting = ARDOP_ARQ_BW_2000_MAX;
	l->listening = true;
}

/*
 * DISC + a ConReq addressed to us with a compatible bandwidth: answer ConAck
 * (carrying the session id and the received-leader timing), tell the host the
 * oncoming TARGET, become IRS pending the first data, and arm the 10 s pending
 * timeout. Mirrors ProcessRcvdARQFrame's DISC/ConReq accept arm (rule 1.2).
 */
static void test_disc_conreq_accept(void **state)
{
	(void)state;

	ardop_link l;
	setup_listening(&l);

	uint8_t payload[2 * ARDOP_PACKED6_SIZE];
	build_conreq("W1ABC", "N0CALL", payload);

	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ARDOP_FT_CON_REQ_2000M;
	in.as.rx.data = payload;
	in.as.rx.data_len = sizeof(payload);
	in.as.rx.leader_ms = 240;

	uint64_t now = 1000000;
	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, now, acts, 8);

	const ardop_action *send = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(send);
	assert_int_equal(send->frame_type, ARDOP_FT_CON_ACK_2000);
	/* ConAck with timing: [type][type^session][t][t][t], t = 240/10 = 24. */
	assert_int_equal(send->data_len, 5);
	uint8_t session = ardop_session_id("W1ABC", "N0CALL");
	assert_int_equal(send->data[0], ARDOP_FT_CON_ACK_2000);
	assert_int_equal(send->data[1], ARDOP_FT_CON_ACK_2000 ^ session);
	assert_int_equal(send->data[2], 24);
	assert_int_equal(send->leader_ms, l.reply_leader_ms);

	const ardop_action *notify = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
	assert_non_null(notify);
	assert_string_equal((const char *)notify->data, "TARGET N0CALL");

	const ardop_action *timer = find_action(acts, n, ARDOP_ACT_SET_TIMER);
	assert_non_null(timer);
	assert_int_equal(timer->deadline, now + 10000 * 12);

	assert_int_equal(l.state, ARDOP_LINK_IRS_CON_ACK);
	assert_true(l.pending);
	assert_int_equal(l.session_id, session);
	assert_int_equal(l.session_bw, 2000);
}

/* ConReq to us but incompatible bandwidth: ConRejBW, REJECTEDBW, stay DISC. */
static void test_disc_conreq_reject_bw(void **state)
{
	(void)state;

	ardop_link l;
	setup_listening(&l);
	l.bw_setting = ARDOP_ARQ_BW_200_FORCED;   /* forces 200 Hz */

	uint8_t payload[2 * ARDOP_PACKED6_SIZE];
	build_conreq("W1ABC", "N0CALL", payload);

	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ARDOP_FT_CON_REQ_2000F;  /* forced 2000 */
	in.as.rx.data = payload;
	in.as.rx.data_len = sizeof(payload);

	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, 1000, acts, 8);

	const ardop_action *send = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(send);
	assert_int_equal(send->frame_type, ARDOP_FT_CON_REJ_BW);
	const ardop_action *notify = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
	assert_non_null(notify);
	assert_string_equal((const char *)notify->data, "REJECTEDBW W1ABC");
	assert_int_equal(l.state, ARDOP_LINK_DISC);
}

/* ConReq addressed to someone else: CANCELPENDING, no frame, stay DISC. */
static void test_disc_conreq_not_for_us(void **state)
{
	(void)state;

	ardop_link l;
	setup_listening(&l);

	uint8_t payload[2 * ARDOP_PACKED6_SIZE];
	build_conreq("W1ABC", "K9XYZ", payload);   /* not N0CALL */

	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ARDOP_FT_CON_REQ_2000M;
	in.as.rx.data = payload;
	in.as.rx.data_len = sizeof(payload);

	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, 1000, acts, 8);

	assert_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));
	const ardop_action *notify = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
	assert_non_null(notify);
	assert_string_equal((const char *)notify->data, "CANCELPENDING");
	assert_int_equal(l.state, ARDOP_LINK_DISC);
}

/* A ConReq while not listening is ignored entirely. */
static void test_disc_conreq_not_listening(void **state)
{
	(void)state;

	ardop_link l;
	setup_listening(&l);
	l.listening = false;

	uint8_t payload[2 * ARDOP_PACKED6_SIZE];
	build_conreq("W1ABC", "N0CALL", payload);

	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ARDOP_FT_CON_REQ_2000M;
	in.as.rx.data = payload;
	in.as.rx.data_len = sizeof(payload);

	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, 1000, acts, 8);
	assert_int_equal(n, 0);
	assert_int_equal(l.state, ARDOP_LINK_DISC);
}

static ardop_link_input ping_input(const uint8_t *payload, int sn, int quality)
{
	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ARDOP_FT_PING;
	in.as.rx.data = payload;
	in.as.rx.data_len = 2 * ARDOP_PACKED6_SIZE;
	in.as.rx.sn = sn;
	in.as.rx.quality = quality;
	return in;
}

/*
 * DISC + a PING to us, PingAck enabled: reply PINGACK carrying the measured S/N
 * and quality, tell the host PINGREPLY, and arm a closing-ID timer under the
 * ping's target call. Mirrors ProcessPingFrame's ack arm.
 */
static void test_disc_ping_replies(void **state)
{
	(void)state;

	ardop_link l;
	setup_listening(&l);
	l.enable_ping_ack = true;

	uint8_t payload[2 * ARDOP_PACKED6_SIZE];
	build_conreq("W1ABC", "N0CALL", payload);   /* caller>target, same layout */

	uint64_t now = 2000000;
	ardop_link_input in = ping_input(payload, 15, 80);
	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, now, acts, 8);

	const ardop_action *send = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(send);
	assert_int_equal(send->frame_type, ARDOP_FT_PING_ACK);
	assert_int_equal(send->data_len, 5);
	assert_int_equal(send->data[0], ARDOP_FT_PING_ACK);
	assert_int_equal(send->data[1], ARDOP_FT_PING_ACK ^ 0xFF);
	/* S/N 15 -> ((15+10)&0x1F)<<3 = 200; quality 80 -> (80-30)/10 = 5;
	 * info = 205 = 0xCD, repeated. */
	assert_int_equal(send->data[2], 0xCD);
	assert_int_equal(send->data[3], 0xCD);

	const ardop_action *notify = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
	assert_non_null(notify);
	assert_string_equal((const char *)notify->data, "PINGREPLY");

	const ardop_action *timer = find_action(acts, n, ARDOP_ACT_SET_TIMER);
	assert_non_null(timer);
	assert_int_equal(timer->deadline, now + 3000 * 12);
	assert_int_equal(l.state, ARDOP_LINK_DISC);   /* a ping does not connect */
}

/* A PING for someone else, or with PingAck turned off, gets no answer on the
 * air. The host is told CANCELPENDING. */
static void test_disc_ping_not_answered(void **state)
{
	(void)state;

	static const struct { const char *target; bool ping_ack; } t[] = {
		{"N0CALL", false}, {"K9XYZ", true},
	};
	for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
		ardop_link l;
		setup_listening(&l);
		l.enable_ping_ack = t[i].ping_ack;

		uint8_t payload[2 * ARDOP_PACKED6_SIZE];
		build_conreq("W1ABC", t[i].target, payload);

		ardop_link_input in = ping_input(payload, 10, 50);
		ardop_action acts[8];
		size_t n = ardop_link_step(&l, &in, 1000, acts, 8);

		assert_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));
		const ardop_action *notify =
			find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
		assert_non_null(notify);
		assert_string_equal((const char *)notify->data,
				    "CANCELPENDING");
	}
}

/*
 * Host CONNECT from DISC: build and send a ConReq encoding our bandwidth and the
 * callsign pair, become ISS awaiting ConAck, set the session id from the pair,
 * and arm the 2 s resend. Exercises the ARDOP_IN_HOST input path end-to-end.
 * Mirrors SendARQConnectRequest (rule 1.1).
 */
static void test_host_connect(void **state)
{
	(void)state;

	assert_true(ardop_rs_init(&g_rs, kRSLens,
				  (int)(sizeof kRSLens / sizeof kRSLens[0])));

	ardop_link l;
	ardop_link_init(&l);
	assert_int_equal(ardop_stationid_from_str("N0CALL", &l.mycall),
			 ARDOP_STATIONID_OK);
	l.bw_setting = ARDOP_ARQ_BW_2000_MAX;
	l.rs = &g_rs;

	ardop_link_input in = {0};
	in.kind = ARDOP_IN_HOST;
	in.as.host.kind = ARDOP_CMD_CONNECT;
	assert_int_equal(ardop_stationid_from_str("W1ABC", &in.as.host.target),
			 ARDOP_STATIONID_OK);
	in.as.host.bandwidth = ARDOP_ARQ_BW_UNDEFINED;  /* use station default */

	uint64_t now = 3000000;
	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, now, acts, 8);

	const ardop_action *send = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(send);
	assert_int_equal(send->frame_type, ARDOP_FT_CON_REQ_2000M);
	assert_int_equal(send->data_len, 18);
	assert_int_equal(send->data[0], ARDOP_FT_CON_REQ_2000M);
	/* ConReq always goes out under session 0xFF, not the stored session. */
	assert_int_equal(send->data[1], ARDOP_FT_CON_REQ_2000M ^ 0xFF);

	/* The 12 data bytes decode back to our call then the target. */
	ardop_stationid a, b;
	assert_int_equal(ardop_stationid_from_bytes(send->data + 2, &a),
			 ARDOP_STATIONID_OK);
	assert_int_equal(ardop_stationid_from_bytes(
				 send->data + 2 + ARDOP_PACKED6_SIZE, &b),
			 ARDOP_STATIONID_OK);
	assert_string_equal(a.str, "N0CALL");
	assert_string_equal(b.str, "W1ABC");

	const ardop_action *timer = find_action(acts, n, ARDOP_ACT_SET_TIMER);
	assert_non_null(timer);
	assert_int_equal(timer->deadline, now + 2000 * 12);

	assert_int_equal(l.state, ARDOP_LINK_ISS_CON_REQ);
	assert_true(l.pending);
	assert_int_equal(l.session_id, ardop_session_id("N0CALL", "W1ABC"));
}

/* An unanswered call stops after the number of tries asked for, says so, and
 * leaves nothing queued to go out on the next one. */
static void test_unanswered_call_gives_up(void **state)
{
	(void)state;
	assert_true(ardop_rs_init(&g_rs, kRSLens,
				  (int)(sizeof kRSLens / sizeof kRSLens[0])));
	static const struct { int asked, sent; } t[] = {{3, 3}, {1, 1}, {0, 5}};
	for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
		ardop_link l;
		ardop_link_init(&l);
		assert_int_equal(ardop_stationid_from_str("N0CALL", &l.mycall),
				 ARDOP_STATIONID_OK);
		l.bw_setting = ARDOP_ARQ_BW_500_MAX;
		l.rs = &g_rs;
		l.tx_len = 10;

		ardop_link_input in = {0};
		in.kind = ARDOP_IN_HOST;
		in.as.host.kind = ARDOP_CMD_CONNECT;
		in.as.host.bandwidth = ARDOP_ARQ_BW_UNDEFINED;
		in.as.host.arg = t[i].asked;
		assert_int_equal(ardop_stationid_from_str("W1ABC",
							  &in.as.host.target),
				 ARDOP_STATIONID_OK);

		ardop_action acts[8];
		uint64_t now = 1000;
		int sent = 0;
		bool failed = false;
		size_t n = ardop_link_step(&l, &in, now, acts, 8);
		for (int k = 0; k < 40; k++) {
			if (find_action(acts, n, ARDOP_ACT_SEND_FRAME))
				sent++;
			const ardop_action *h =
				find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
			static const char want[] =
				"STATUS CONNECT TO W1ABC FAILED!";
			if (h && h->data_len == sizeof want - 1
			    && !memcmp(h->data, want, sizeof want - 1))
				failed = true;
			now += 12000;
			in = (ardop_link_input){.kind = ARDOP_IN_NONE};
			n = ardop_link_step(&l, &in, now, acts, 8);
		}
		assert_int_equal(sent, t[i].sent);
		assert_true(failed);
		assert_int_equal(l.state, ARDOP_LINK_DISC);
		assert_int_equal(l.tx_len, 0);
	}
}

/* A CONNECT while already connected/connecting is ignored. */
static void test_host_connect_ignored_when_busy(void **state)
{
	(void)state;

	ardop_link l;
	ardop_link_init(&l);
	l.state = ARDOP_LINK_ISS;   /* already in a session */

	ardop_link_input in = {0};
	in.kind = ARDOP_IN_HOST;
	in.as.host.kind = ARDOP_CMD_CONNECT;
	assert_int_equal(ardop_stationid_from_str("W1ABC", &in.as.host.target),
			 ARDOP_STATIONID_OK);

	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, 1000, acts, 8);
	assert_int_equal(n, 0);
	assert_int_equal(l.state, ARDOP_LINK_ISS);
}

/* Drive a link from DISC through a CONNECT so it is ISS awaiting a ConAck. */
static void connect_as_iss(ardop_link *l)
{
	assert_true(ardop_rs_init(&g_rs, kRSLens,
				  (int)(sizeof kRSLens / sizeof kRSLens[0])));
	ardop_link_init(l);
	assert_int_equal(ardop_stationid_from_str("N0CALL", &l->mycall),
			 ARDOP_STATIONID_OK);
	l->bw_setting = ARDOP_ARQ_BW_2000_MAX;
	l->rs = &g_rs;

	ardop_link_input in = {0};
	in.kind = ARDOP_IN_HOST;
	in.as.host.kind = ARDOP_CMD_CONNECT;
	assert_int_equal(ardop_stationid_from_str("W1ABC", &in.as.host.target),
			 ARDOP_STATIONID_OK);
	in.as.host.bandwidth = ARDOP_ARQ_BW_UNDEFINED;

	ardop_action acts[8];
	(void)ardop_link_step(l, &in, 100, acts, 8);
	assert_int_equal(l->state, ARDOP_LINK_ISS_CON_REQ);
}

/*
 * ISS awaiting ConAck + the IRS's ConAck: adopt the negotiated width, reply with
 * our own ConAck carrying our received-leader timing (three-way handshake), and
 * move to ISS_CON_ACK connected. Mirrors the ISS/ISSConReq ConAck arm (rule 1.4).
 */
static void test_iss_conreq_gets_conack(void **state)
{
	(void)state;

	ardop_link l;
	connect_as_iss(&l);
	uint8_t session = l.session_id;

	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ARDOP_FT_CON_ACK_2000;
	in.as.rx.leader_ms = 250;

	uint64_t now = 200;
	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, now, acts, 8);

	const ardop_action *send = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(send);
	assert_int_equal(send->frame_type, ARDOP_FT_CON_ACK_2000);
	assert_int_equal(send->data_len, 5);
	assert_int_equal(send->data[0], ARDOP_FT_CON_ACK_2000);
	assert_int_equal(send->data[1], ARDOP_FT_CON_ACK_2000 ^ session);
	assert_int_equal(send->data[2], 25);   /* 250 ms / 10 */

	assert_int_equal(l.state, ARDOP_LINK_ISS_CON_ACK);
	assert_int_equal(l.session_bw, 2000);
	assert_false(l.pending);
}

/* The station we called turns us down: tell the host why, send nothing more, and
 * go back to DISC. */
static void test_iss_conreq_rejected(void **state)
{
	(void)state;

	static const struct { uint8_t frame; const char *says; } t[] = {
		{ARDOP_FT_CON_REJ_BUSY, "REJECTEDBUSY W1ABC"},
		{ARDOP_FT_CON_REJ_BW, "REJECTEDBW W1ABC"},
	};
	for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
		ardop_link l;
		connect_as_iss(&l);

		ardop_link_input in = rx_frame(t[i].frame);
		ardop_action acts[8];
		size_t n = ardop_link_step(&l, &in, 200, acts, 8);

		assert_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));
		const ardop_action *notify =
			find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
		assert_non_null(notify);
		assert_string_equal((const char *)notify->data, t[i].says);
		assert_int_equal(l.state, ARDOP_LINK_DISC);
	}
}

/* Drive a listening link through a ConReq so it is IRS awaiting the ISS ConAck. */
static void accept_as_irs(ardop_link *l)
{
	setup_listening(l);

	uint8_t payload[2 * ARDOP_PACKED6_SIZE];
	build_conreq("W1ABC", "N0CALL", payload);

	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ARDOP_FT_CON_REQ_2000M;
	in.as.rx.data = payload;
	in.as.rx.data_len = sizeof(payload);
	in.as.rx.leader_ms = 240;

	ardop_action acts[8];
	(void)ardop_link_step(l, &in, 1000, acts, 8);
	assert_int_equal(l->state, ARDOP_LINK_IRS_CON_ACK);
}

/*
 * IRS awaiting the ISS ConAck + that ConAck: complete the handshake -- adopt the
 * width, tell the host CONNECTED, answer with a DataACK carrying the decode
 * quality, become IRS_DATA. Mirrors the ISS-ConAck arm of the IRS/IRSConAck
 * state (rule 1.4).
 */
static void test_irs_conack_completes(void **state)
{
	(void)state;

	ardop_link l;
	accept_as_irs(&l);
	uint8_t session = l.session_id;

	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ARDOP_FT_CON_ACK_2000;
	in.as.rx.quality = 75;

	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, 2000, acts, 8);

	const ardop_action *notify = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
	assert_non_null(notify);
	assert_string_equal((const char *)notify->data, "CONNECTED W1ABC 2000");

	const ardop_action *send = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(send);
	/* DataACK carrying quality 75. */
	uint8_t ack = ardop_quality_to_ack_type(75);
	assert_int_equal(send->frame_type, ack);
	assert_int_equal(send->data_len, 2);
	assert_int_equal(send->data[0], ack);
	assert_int_equal(send->data[1], ack ^ session);

	assert_int_equal(l.state, ARDOP_LINK_IRS_DATA);
	assert_false(l.pending);
	assert_int_equal(l.session_bw, 2000);
}

/* Drive a link all the way to connected IRS_DATA. */
static void connected_as_irs(ardop_link *l)
{
	accept_as_irs(l);

	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ARDOP_FT_CON_ACK_2000;
	in.as.rx.quality = 75;

	ardop_action acts[8];
	(void)ardop_link_step(l, &in, 2000, acts, 8);
	assert_int_equal(l->state, ARDOP_LINK_IRS_DATA);
}

/* Whether the host was told @p text. */
static bool told_host(const ardop_action *acts, size_t n, const char *text)
{
	for (size_t i = 0; i < n; i++)
		if (acts[i].kind == ARDOP_ACT_NOTIFY_HOST
		    && strcmp((const char *)acts[i].data, text) == 0)
			return true;
	return false;
}

static ardop_link_input data_frame(uint8_t ft, const uint8_t *payload,
				   int len, int quality)
{
	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ft;
	in.as.rx.data = payload;
	in.as.rx.data_len = len;
	in.as.rx.quality = quality;
	return in;
}

/*
 * Connected IRS + a good data frame: deliver the payload to the host and ACK
 * with the decode quality. A repeat, in the same mode or a slower one, is ACKed
 * again but not delivered twice. The next frame (alternated type) is delivered.
 */
static void test_irs_data_deliver_and_dedup(void **state)
{
	(void)state;

	ardop_link l;
	connected_as_irs(&l);
	uint8_t session = l.session_id;

	const uint8_t payload[] = {0xDE, 0xAD, 0xBE, 0xEF, 0x12, 0x34};

	/* First data frame (even, 0x42): delivered and ACKed. */
	ardop_link_input in = data_frame(0x42, payload, sizeof(payload), 80);
	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, 3000, acts, 8);

	const ardop_action *deliver = find_action(acts, n,
						  ARDOP_ACT_DELIVER_DATA);
	assert_non_null(deliver);
	assert_int_equal(deliver->data_len, sizeof(payload));
	assert_memory_equal(deliver->data, payload, sizeof(payload));

	const ardop_action *ack = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(ack);
	assert_int_equal(ack->frame_type, ardop_quality_to_ack_type(80));
	assert_int_equal(ack->data[1], ardop_quality_to_ack_type(80) ^ session);

	/* Same frame again (ISS missed our ACK): re-ACK, do NOT re-deliver. */
	in = data_frame(0x42, payload, sizeof(payload), 78);
	n = ardop_link_step(&l, &in, 4000, acts, 8);
	assert_null(find_action(acts, n, ARDOP_ACT_DELIVER_DATA));
	assert_non_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));

	/* The next frame (odd, 0x43): delivered again. */
	const uint8_t payload2[] = {0x55, 0x66};
	in = data_frame(0x43, payload2, sizeof(payload2), 82);
	n = ardop_link_step(&l, &in, 5000, acts, 8);
	deliver = find_action(acts, n, ARDOP_ACT_DELIVER_DATA);
	assert_non_null(deliver);
	assert_int_equal(deliver->data_len, sizeof(payload2));
	assert_memory_equal(deliver->data, payload2, sizeof(payload2));

	/* The ISS took our ACK for a NAK and repeats it in a slower mode. */
	in = data_frame(0x4D, payload2, sizeof(payload2), 82);
	n = ardop_link_step(&l, &in, 6000, acts, 8);
	assert_null(find_action(acts, n, ARDOP_ACT_DELIVER_DATA));
	assert_non_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));

	/* And what comes after that is new. */
	in = data_frame(0x4C, payload, sizeof(payload), 82);
	n = ardop_link_step(&l, &in, 7000, acts, 8);
	assert_non_null(find_action(acts, n, ARDOP_ACT_DELIVER_DATA));
}

/*
 * A frame that can't be read may have had its type misread as well. One of the
 * type ACKed last gets another ACK only if its contents look like a repeat, since
 * an ACK could otherwise lose data nobody received. The next frame gets its NAK.
 */
static void test_irs_unreadable_repeat(void **state)
{
	(void)state;

	ardop_link l;
	connected_as_irs(&l);
	const uint8_t payload[] = {0xDE, 0xAD};
	ardop_action acts[8];

	ardop_link_input in = data_frame(0x42, payload, sizeof(payload), 80);
	(void)ardop_link_step(&l, &in, 3000, acts, 8);

	in = rx_frame(0x42);
	in.as.rx.kind = ARDOP_EV_FRAME_BAD;
	in.as.rx.quality = 50;
	size_t n = ardop_link_step(&l, &in, 4000, acts, 8);
	assert_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));

	in.as.rx.repeat = true;
	n = ardop_link_step(&l, &in, 5000, acts, 8);
	assert_null(find_action(acts, n, ARDOP_ACT_DELIVER_DATA));
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ardop_quality_to_ack_type(50));

	/* The same even/odd bit in another mode: a NAK could split the frame. */
	in = rx_frame(0x50);
	in.as.rx.kind = ARDOP_EV_FRAME_BAD;
	n = ardop_link_step(&l, &in, 5500, acts, 8);
	assert_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));

	in = rx_frame(0x43);
	in.as.rx.kind = ARDOP_EV_FRAME_BAD;
	in.as.rx.quality = 50;
	n = ardop_link_step(&l, &in, 6000, acts, 8);
	s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ardop_quality_to_nak_type(50));
}

/* Connected IRS + a failed data decode (new frame): NAK with quality. */
static void test_irs_data_nak(void **state)
{
	(void)state;

	ardop_link l;
	connected_as_irs(&l);

	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_BAD;
	in.as.rx.frame_type = 0x42;
	in.as.rx.quality = 40;

	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, 3000, acts, 8);

	assert_null(find_action(acts, n, ARDOP_ACT_DELIVER_DATA));
	const ardop_action *nak = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(nak);
	assert_int_equal(nak->frame_type, ardop_quality_to_nak_type(40));
}

static uint8_t g_tx[4096];

/* Drive a link to ISS_CON_ACK (connected, awaiting the IRS's DataACK), with a
 * TX queue attached. */
static void iss_to_con_ack(ardop_link *l)
{
	connect_as_iss(l);   /* -> ISS_CON_REQ, rs + mycall + 2000-max set */
	l->fast_start = false;   /* most tests walk the ladder from the bottom. */
	l->tx_data = g_tx;
	l->tx_cap = sizeof(g_tx);

	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ARDOP_FT_CON_ACK_2000;
	in.as.rx.leader_ms = 240;
	ardop_action acts[8];
	(void)ardop_link_step(l, &in, 200, acts, 8);
	assert_int_equal(l->state, ARDOP_LINK_ISS_CON_ACK);
}

static ardop_link_input host_send(const uint8_t *data, size_t len)
{
	ardop_link_input in = {0};
	in.kind = ARDOP_IN_HOST;
	in.as.host.kind = ARDOP_CMD_SEND_DATA;
	in.as.host.data = data;
	in.as.host.data_len = len;
	return in;
}

/* Host SEND_DATA appends to the queue and reports the new depth. */
static void test_host_send_data_queues(void **state)
{
	(void)state;

	ardop_link l;
	iss_to_con_ack(&l);

	const uint8_t data[] = {1, 2, 3, 4, 5};
	ardop_link_input in = host_send(data, sizeof(data));
	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, 300, acts, 8);

	assert_int_equal(l.tx_len, 5);
	const ardop_action *notify = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
	assert_non_null(notify);
	assert_string_equal((const char *)notify->data, "BUFFER 5");
}

/*
 * Connected IRS with data waiting: when the ISS goes idle, BREAK to take the
 * link. AUTOBREAK is on unless the host turns it off, so nothing here sets it.
 */
static void test_irs_breaks_to_send_by_default(void **state)
{
	(void)state;

	ardop_link l;
	connected_as_irs(&l);
	l.tx_data = g_tx;
	l.tx_cap = sizeof(g_tx);

	const uint8_t data[] = {1, 2, 3, 4};
	ardop_link_input q = host_send(data, sizeof(data));
	ardop_action acts[8];
	(void)ardop_link_step(&l, &q, 3000, acts, 8);
	assert_int_equal(l.tx_len, sizeof(data));

	ardop_link_input in = rx_frame(ARDOP_FT_IDLE);
	size_t n = ardop_link_step(&l, &in, 4000, acts, 8);

	const ardop_action *brk = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(brk);
	assert_int_equal(brk->frame_type, ARDOP_FT_BREAK);
	assert_int_equal(l.state, ARDOP_LINK_IRS_TO_ISS);
}

/*
 * ISS awaiting the IRS DataACK, with data queued: on the DataACK, tell the host
 * CONNECTED and send the first data frame at the most-robust mode for the
 * bandwidth, even parity (last acked seeded odd). Mirrors the ISS ConAck+DataACK
 * arm feeding the first GetNextFrameData send.
 */
static void test_iss_sends_first_data(void **state)
{
	(void)state;

	ardop_link l;
	iss_to_con_ack(&l);
	uint8_t session = l.session_id;

	/* Queue some payload. */
	const uint8_t payload[] = {0xAA, 0xBB, 0xCC, 0xDD};
	ardop_link_input q = host_send(payload, sizeof(payload));
	ardop_action acts[8];
	(void)ardop_link_step(&l, &q, 300, acts, 8);

	/* The IRS's DataACK completes the handshake. */
	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ardop_quality_to_ack_type(90);   /* a DataACK */
	size_t n = ardop_link_step(&l, &in, 400, acts, 8);

	const ardop_action *notify = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
	assert_non_null(notify);
	assert_string_equal((const char *)notify->data, "CONNECTED W1ABC 2000");

	const ardop_action *send = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(send);
	/* 2000-Hz ladder, most robust first = 0x4C; even (base is even, seed odd). */
	assert_int_equal(send->frame_type, 0x4C);
	assert_int_equal(send->data[0], 0x4C);
	assert_int_equal(send->data[1], 0x4C ^ session);
	assert_true(send->data_len > 2);
	assert_int_equal(l.state, ARDOP_LINK_ISS);
	assert_int_equal(l.outstanding_len, sizeof(payload));
}

static ardop_link_input dataack(int quality)
{
	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ardop_quality_to_ack_type(quality);
	return in;
}

static ardop_link_input datanak(int quality)
{
	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ardop_quality_to_nak_type(quality);
	return in;
}

/*
 * With nothing to send, the ISS sends IDLE and repeats it until it's answered.
 * Once the IRS BREAKs and takes the link, the repeats stop, or they would go out
 * on top of what the new ISS is sending.
 */
static void test_idle_repeats_stop_after_break(void **state)
{
	(void)state;

	ardop_link l;
	iss_to_con_ack(&l);

	/* Empties out to IDLE, arming a 2000 ms repeat for the IDLE it sends. */
	ardop_action acts[8];
	ardop_link_input in = dataack(90);
	size_t n = ardop_link_step(&l, &in, 400, acts, 8);
	assert_int_equal(l.state, ARDOP_LINK_IDLE);
	const ardop_action *send = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(send);
	assert_int_equal(send->frame_type, ARDOP_FT_IDLE);

	/* The IRS BREAKs: we yield the link. */
	in = rx_frame(ARDOP_FT_BREAK);
	(void)ardop_link_step(&l, &in, 500, acts, 8);
	assert_int_equal(l.state, ARDOP_LINK_IRS_FROM_ISS);

	/* Well past the time for repeating the IDLE: nothing is sent. */
	ardop_link_input none = {0};
	none.kind = ARDOP_IN_NONE;
	n = ardop_link_step(&l, &none, 30000, acts, 8);
	assert_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));
}

/* Reach connected ISS with `len` payload queued and the first frame sent. */
static void iss_sending(ardop_link *l, size_t len)
{
	iss_to_con_ack(l);
	static uint8_t big[2048];
	for (size_t i = 0; i < len; i++)
		big[i] = (uint8_t)i;
	ardop_link_input q = host_send(big, len);
	ardop_action acts[8];
	(void)ardop_link_step(l, &q, 300, acts, 8);
	/* First DataACK completes the handshake and sends the first frame. */
	ardop_link_input ack = dataack(90);
	(void)ardop_link_step(l, &ack, 400, acts, 8);
	assert_int_equal(l->state, ARDOP_LINK_ISS);
}

/*
 * Connected ISS draining the queue: each DataACK confirms the outstanding frame
 * (dropping its bytes), alternates the even/odd frame type, and sends the next;
 * when the queue empties the ISS falls to IDLE. Mode 0 for 2000 Hz is 0x4C, a
 * 32-byte frame, so 80 bytes take three frames (the last is short).
 */
static void test_iss_data_drain(void **state)
{
	(void)state;

	ardop_link l;
	iss_sending(&l, 80);   /* first frame 0x4C (32 B) sent; tx_len 80. */
	assert_int_equal(l.last_data_sent, 0x4C);
	assert_int_equal(l.outstanding_len, 32);

	ardop_action acts[8];

	/* ACK #1: drop 32 -> 48 left, send 0x4D (toggled). The host is told how
	 * much is left, which is what Pat shows progress from. */
	ardop_link_input in = dataack(90);
	size_t n = ardop_link_step(&l, &in, 500, acts, 8);
	assert_int_equal(l.tx_len, 48);
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, 0x4D);
	const ardop_action *buf = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
	assert_non_null(buf);
	assert_string_equal((const char *)buf->data, "BUFFER 48");

	/* ACK #2: drop 32 -> 16 left, send 0x4C, carrying the last 16 bytes. */
	in = dataack(90);
	n = ardop_link_step(&l, &in, 600, acts, 8);
	assert_int_equal(l.tx_len, 16);
	s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_int_equal(s->frame_type, 0x4C);
	assert_int_equal(l.outstanding_len, 16);

	/* ACK #3: drop 16 -> empty, IDLE. */
	in = dataack(90);
	n = ardop_link_step(&l, &in, 700, acts, 8);
	assert_int_equal(l.tx_len, 0);
	s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_int_equal(s->frame_type, ARDOP_FT_IDLE);
	assert_int_equal(l.state, ARDOP_LINK_IDLE);
}

/*
 * Gear-shift up then down. With plenty of data queued and high-quality ACKs the
 * ISS shifts up from mode 0 (0x4C) to mode 1 (0x4A) once it has >= 2 ACKs; a
 * subsequent NAK on the freshly-entered mode (which has never worked, so one NAK
 * suffices) shifts back down to mode 0.
 */
static void test_iss_gearshift(void **state)
{
	(void)state;

	ardop_link l;
	iss_sending(&l, 500);   /* first frame at mode 0. */
	assert_int_equal(l.mode_ptr, 0);

	ardop_action acts[8];

	/* ACK #1 (ack_ctr becomes 1): not enough to shift up yet. */
	ardop_link_input in = dataack(90);
	(void)ardop_link_step(&l, &in, 500, acts, 8);
	assert_int_equal(l.mode_ptr, 0);

	/* ACK #2 (ack_ctr 2, quality above threshold, data remains): shift up. */
	in = dataack(90);
	size_t n = ardop_link_step(&l, &in, 600, acts, 8);
	assert_int_equal(l.mode_ptr, 1);
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, 0x4A);   /* mode 1. */

	/* NAK on mode 1 (never worked -> DownNAKS = 1): shift back to mode 0. */
	in = datanak(40);
	n = ardop_link_step(&l, &in, 700, acts, 8);
	assert_int_equal(l.mode_ptr, 0);
	s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);   /* a shift resends immediately. */
	assert_int_equal(s->frame_type, 0x4C);   /* back at mode 0. */
}

/*
 * The repeat timer: while awaiting a response, a NONE step before the deadline
 * does nothing; once the deadline passes it resends the outstanding frame (here
 * the ConReq) and re-arms. Mirrors the CheckTimers repeat path.
 */
static void test_timer_repeat_resends(void **state)
{
	(void)state;

	ardop_link l;
	connect_as_iss(&l);   /* ISS_CON_REQ; ConReq (0x34) armed at now 100. */

	ardop_link_input none = {0};
	none.kind = ARDOP_IN_NONE;
	ardop_action acts[8];

	/* Well before the 2 s repeat deadline: nothing. */
	size_t n = ardop_link_step(&l, &none, 1000, acts, 8);
	assert_int_equal(n, 0);

	/* Past the deadline (2000 ms = 24000 samples after now 100): resend. */
	n = ardop_link_step(&l, &none, 100 + 24000, acts, 8);
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ARDOP_FT_CON_REQ_2000M);

	/* Once the ConReq is answered, our ConAck is what gets repeated. */
	ardop_link_input in = rx_frame(ARDOP_FT_CON_ACK_2000);
	in.as.rx.leader_ms = 240;
	(void)ardop_link_step(&l, &in, 25000, acts, 8);
	n = ardop_link_step(&l, &none, 25000 + 60000, acts, 8);
	s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ARDOP_FT_CON_ACK_2000);
}

/*
 * The pending timeout: an IRS that answered a ConReq but never saw the ISS
 * complete the handshake gives up after 10 s -- DISCONNECTED, back to DISC.
 * Mirrors tmrIRSPendingTimeout.
 */
static void test_timer_pending_timeout(void **state)
{
	(void)state;

	ardop_link l;
	accept_as_irs(&l);   /* IRS_CON_ACK; pending deadline set at now 1000. */

	ardop_link_input none = {0};
	none.kind = ARDOP_IN_NONE;
	ardop_action acts[8];

	/* 10 s = 120000 samples after now 1000. */
	size_t n = ardop_link_step(&l, &none, 1000 + 120000, acts, 8);
	const ardop_action *notify = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
	assert_non_null(notify);
	assert_string_equal((const char *)notify->data, "DISCONNECTED");
	assert_int_equal(l.state, ARDOP_LINK_DISC);
}

/*
 * idle_timeout: a session with no data moving either way hangs up by itself.
 * Data that gets through starts the wait again, and 0 turns it off.
 */
static void test_idle_timeout(void **state)
{
	(void)state;
	ardop_action acts[8];
	const ardop_link_input ack = dataack(90);
	const ardop_link_input none = {.kind = ARDOP_IN_NONE};

	/* Nothing to send: DISC goes 5 s after CONNECTED. The peer may be
	 * answering our last IDLE, so it takes our turn, after their next ACK. */
	ardop_link l;
	iss_to_con_ack(&l);
	l.idle_timeout = 5;
	(void)ardop_link_step(&l, &ack, 400, acts, 8);
	size_t n = ardop_link_step(&l, &none, 400 + 60000, acts, 8);
	assert_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));
	n = ardop_link_step(&l, &ack, 400 + 60100, acts, 8);
	const ardop_action *notify = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
	assert_non_null(notify);
	assert_string_equal((const char *)notify->data,
			    "STATUS INITIATING ARQ DISCONNECT");
	const ardop_action *send = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(send);
	assert_int_equal(send->frame_type, ARDOP_FT_DISC);

	/* An ACK of data at 50000 puts it off, so at 60400 data still goes. */
	iss_sending(&l, 80);
	l.idle_timeout = 5;
	(void)ardop_link_step(&l, &ack, 50000, acts, 8);
	(void)ardop_link_step(&l, &none, 400 + 60000, acts, 8);
	n = ardop_link_step(&l, &ack, 400 + 60100, acts, 8);
	send = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(send);
	assert_true(ardop_frame_is_data(send->frame_type));

	/* Off. 500000 is still short of the 120 s limit on hearing nothing. */
	iss_to_con_ack(&l);
	l.idle_timeout = 0;
	(void)ardop_link_step(&l, &ack, 400, acts, 8);
	n = ardop_link_step(&l, &none, 400 + 500000, acts, 8);
	assert_null(find_action(acts, n, ARDOP_ACT_NOTIFY_HOST));
	assert_int_equal(l.state, ARDOP_LINK_IDLE);
}

#define POOR_MSG "STATUS POOR LINK, ENDING SESSION"

/* Receive one data frame, good or unreadable, every 4 s from @p from up to
 * @p to (in seconds), with every @p good_every-th one good (0: none). Returns
 * the second the link was called poor, or 0. */
static int receive_slowly(ardop_link *l, int from, int to, int good_every)
{
	static const uint8_t payload[32] = {1};
	ardop_action acts[8];
	const ardop_link_input none = {.kind = ARDOP_IN_NONE};
	uint8_t ft = 0x4C;                  /* 4FSK.500.100S.E: 32 bytes. */

	for (int s = from, k = 1; s < to; s++) {
		const uint64_t now = (uint64_t)s * 12000;
		size_t n = ardop_link_step(l, &none, now, acts, 8);
		const ardop_action *a = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
		if (a && strcmp((const char *)a->data, POOR_MSG) == 0)
			return s;
		if ((s - from) % 4 != 3)
			continue;
		ardop_link_input in = data_frame(ft, payload, sizeof(payload), 60);
		if (good_every && k++ % good_every == 0)
			ft ^= 1;
		else
			in.as.rx.kind = ARDOP_EV_FRAME_BAD;
		(void)ardop_link_step(l, &in, now, acts, 8);
	}
	return 0;
}

/*
 * poor_timeout: a link that hardly moves any data is given up even though a
 * frame gets through now and then, and one that is only slow is kept.
 */
static void test_poor_link(void **state)
{
	(void)state;
	ardop_action acts[8];
	const ardop_link_input ack = dataack(90);
	ardop_link l;

	/* 1 frame of 10: 96 bytes in 2 minutes. idle_timeout alone keeps it. */
	connected_as_irs(&l);
	assert_in_range(receive_slowly(&l, 0, 600, 10), 119, 122);
	assert_true(l.disc_pending);

	connected_as_irs(&l);
	l.poor_timeout = 0;
	assert_int_equal(receive_slowly(&l, 0, 600, 10), 0);

	/* 1 frame of 4 is slow, but gets 224 bytes through in 2 minutes. */
	connected_as_irs(&l);
	assert_int_equal(receive_slowly(&l, 0, 600, 4), 0);

	/* Good for 5 minutes, then poor: it is the last 2 minutes that count. */
	connected_as_irs(&l);
	assert_int_equal(receive_slowly(&l, 0, 300, 1), 0);
	const int poor = receive_slowly(&l, 300, 900, 10);
	assert_in_range(poor, 400, 430);

	/* A sender with little to say: IDLE, and no failed frames. */
	connected_as_irs(&l);
	l.idle_timeout = 0;
	for (int s = 0; s < 600; s += 2) {
		const ardop_link_input idle = rx_frame(ARDOP_FT_IDLE);
		(void)ardop_link_step(&l, &idle, (uint64_t)s * 12000, acts, 8);
		assert_int_equal(receive_slowly(&l, s, s + 1, 0), 0);
	}

	/* Sending, with only every 60th second bringing an ACK. */
	const ardop_link_input none = {.kind = ARDOP_IN_NONE};
	iss_sending(&l, 2000);
	l.modes_len = 1;                    /* Stay in the first, smallest mode. */
	int gave_up = 0;
	for (int s = 1; s < 600 && !gave_up; s++) {
		size_t n = ardop_link_step(&l, s % 60 ? &none : &ack,
					   (uint64_t)s * 12000, acts, 8);
		const ardop_action *a = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
		if (a && strcmp((const char *)a->data, POOR_MSG) == 0)
			gave_up = s;
	}
	assert_in_range(gave_up, 115, 125);
}

/* A session that ends with data queued says that the queue is empty before it says
 * DISCONNECTED. Pat holds on to the session for 30 s without that. */
static void test_disconnect_empties_buffer(void **state)
{
	(void)state;
	ardop_action acts[8];
	const ardop_link_input disc = rx_frame(ARDOP_FT_DISC);
	ardop_link l;

	iss_sending(&l, 80);
	const size_t n = ardop_link_step(&l, &disc, 50000, acts, 8);
	assert_in_range(n, 3, 8);
	assert_int_equal(acts[0].kind, ARDOP_ACT_NOTIFY_HOST);
	assert_string_equal((const char *)acts[0].data, "BUFFER 0");
	assert_int_equal(acts[1].kind, ARDOP_ACT_NOTIFY_HOST);
	assert_string_equal((const char *)acts[1].data, "DISCONNECTED");
}

/* Drive a connected ISS to IDLE (queue empty). */
static void iss_idle(ardop_link *l)
{
	iss_to_con_ack(l);
	ardop_link_input ack = dataack(90);
	ardop_action acts[8];
	(void)ardop_link_step(l, &ack, 400, acts, 8);
	assert_int_equal(l->state, ARDOP_LINK_IDLE);
}

/*
 * Idling: a DataACK to an IDLE with nothing queued keeps idling (no data frame);
 * once the host queues data, the next DataACK resumes sending. Mirrors the IDLE
 * arm's "ACK with data -> ISS Data" path.
 */
static void test_idle_resumes_on_data(void **state)
{
	(void)state;

	ardop_link l;
	iss_idle(&l);

	ardop_action acts[8];

	/* ACK while still empty: keep idling, send nothing new. */
	ardop_link_input ack = dataack(90);
	size_t n = ardop_link_step(&l, &ack, 500, acts, 8);
	assert_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));
	assert_int_equal(l.state, ARDOP_LINK_IDLE);

	/* Host queues data. */
	const uint8_t data[] = {1, 2, 3, 4, 5, 6, 7, 8};
	ardop_link_input q = host_send(data, sizeof(data));
	(void)ardop_link_step(&l, &q, 600, acts, 8);

	/* Next ACK resumes sending a data frame. */
	ack = dataack(90);
	n = ardop_link_step(&l, &ack, 700, acts, 8);
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, 0x4C);   /* mode 0 data frame. */
	assert_int_equal(l.state, ARDOP_LINK_ISS);
}

/*
 * The peer hangs up, whether we were receiving or idle: tell the host, answer
 * END, and identify when the closing-ID timer runs out 3 s later.
 */
static void test_peer_disconnects(void **state)
{
	(void)state;

	for (int idle = 0; idle < 2; idle++) {
		ardop_link l;
		if (idle)
			iss_idle(&l);
		else
			connected_as_irs(&l);
		l.rs = &g_rs;
		uint8_t session = l.session_id;

		ardop_link_input in = rx_frame(ARDOP_FT_DISC);
		ardop_action acts[8];
		size_t n = ardop_link_step(&l, &in, 6000, acts, 8);

		const ardop_action *notify =
			find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
		assert_non_null(notify);
		assert_string_equal((const char *)notify->data, "DISCONNECTED");
		const ardop_action *s =
			find_action(acts, n, ARDOP_ACT_SEND_FRAME);
		assert_non_null(s);
		assert_int_equal(s->frame_type, ARDOP_FT_END);
		assert_int_equal(s->data[1], ARDOP_FT_END ^ session);
		assert_int_equal(l.state, ARDOP_LINK_DISC);
		assert_int_equal(l.last_session_id, session);

		const ardop_link_input none = {.kind = ARDOP_IN_NONE};
		n = ardop_link_step(&l, &none, 6000 + 36000, acts, 8);
		s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
		assert_non_null(s);
		assert_int_equal(s->frame_type, ARDOP_FT_ID);
	}
}

/* The ISS missed our ACK and repeats its ConAck: ACK again, or it never
 * finishes connecting. */
static void test_irs_reacks_repeated_conack(void **state)
{
	(void)state;

	ardop_link l;
	connected_as_irs(&l);
	ardop_link_input in = rx_frame(ARDOP_FT_CON_ACK_2000);
	in.as.rx.quality = 75;
	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, 30000, acts, 8);
	assert_null(find_action(acts, n, ARDOP_ACT_NOTIFY_HOST));
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ardop_quality_to_ack_type(75));
	assert_int_equal(l.state, ARDOP_LINK_IRS_DATA);
}

/* The caller missed our ConAck and repeats its ConReq: answer again. */
static void test_irs_answers_repeated_conreq(void **state)
{
	(void)state;

	ardop_link l;
	accept_as_irs(&l);
	uint8_t payload[2 * ARDOP_PACKED6_SIZE];
	build_conreq("W1ABC", "N0CALL", payload);
	ardop_link_input in = rx_frame(ARDOP_FT_CON_REQ_2000M);
	in.as.rx.data = payload;
	in.as.rx.data_len = sizeof(payload);
	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, 30000, acts, 8);
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ARDOP_FT_CON_ACK_2000);
	assert_int_equal(l.state, ARDOP_LINK_IRS_CON_ACK);

	/* Someone else calling meanwhile is ignored. */
	build_conreq("K9XYZ", "N0CALL", payload);
	n = ardop_link_step(&l, &in, 60000, acts, 8);
	assert_int_equal(n, 0);
	assert_string_equal(l.remote.str, "W1ABC");
}

/* A frame type ACKed before a turnover says nothing about the next sender's
 * frames: a new one of that type that fails must be NAKed, not ACKed. */
static void test_turnover_forgets_acked_type(void **state)
{
	(void)state;

	ardop_link l;
	iss_idle(&l);
	l.last_acked_type = 0x4C;
	l.last_data_to_host = 0x4C;
	ardop_link_input in = rx_frame(ARDOP_FT_BREAK);
	ardop_action acts[8];
	(void)ardop_link_step(&l, &in, 500, acts, 8);

	in = rx_frame(0x4C);
	in.as.rx.kind = ARDOP_EV_FRAME_BAD;
	in.as.rx.quality = 50;
	size_t n = ardop_link_step(&l, &in, 9000, acts, 8);
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ardop_quality_to_nak_type(50));
}

/* The even/odd bit carries on over a turnover. RMS Trimode remembers the last type
 * it ACKed, so a first frame of the same type could be ACKed and thrown away. */
static void test_turnover_keeps_parity(void **state)
{
	(void)state;

	ardop_link l;
	iss_sending(&l, 5);
	const uint8_t before = l.last_data_sent;
	ardop_action acts[8];
	ardop_link_input in = dataack(90);
	(void)ardop_link_step(&l, &in, 500, acts, 8);
	assert_int_equal(l.state, ARDOP_LINK_IDLE);

	/* Their turn, and then ours again. */
	in = rx_frame(ARDOP_FT_BREAK);
	(void)ardop_link_step(&l, &in, 1000, acts, 8);
	const uint8_t bytes[] = {1, 2, 3};
	in = data_frame(0x4C, bytes, sizeof(bytes), 90);
	(void)ardop_link_step(&l, &in, 2000, acts, 8);
	assert_int_equal(l.state, ARDOP_LINK_IRS_DATA);
	in = host_send(bytes, sizeof(bytes));
	(void)ardop_link_step(&l, &in, 3000, acts, 8);
	in = rx_frame(ARDOP_FT_IDLE);
	(void)ardop_link_step(&l, &in, 4000, acts, 8);
	assert_int_equal(l.state, ARDOP_LINK_IRS_TO_ISS);

	in = dataack(90);
	size_t n = ardop_link_step(&l, &in, 5000, acts, 8);
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_true(ardop_frame_is_data(s->frame_type));
	assert_int_not_equal(s->frame_type & 1, before & 1);
}

/* The ACK for a BREAK can be lost, and the new ISS then repeats the BREAK until it
 * hears one. Every repeat must be ACKed, or the session dies there. */
static void test_repeated_break_is_acked(void **state)
{
	(void)state;

	ardop_link l;
	iss_idle(&l);
	ardop_action acts[8];
	const uint8_t bytes[] = {1, 2, 3};
	const ardop_link_state expected[] = {ARDOP_LINK_IRS_FROM_ISS, ARDOP_LINK_IRS_DATA};
	for (int settled = 0; settled < 2; settled++) {
		for (int i = 0; i < 3; i++) {
			ardop_link_input in = rx_frame(ARDOP_FT_BREAK);
			size_t n = ardop_link_step(&l, &in, 500 + 1000 * (uint64_t)i, acts, 8);
			const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
			assert_non_null(s);
			assert_int_equal(s->frame_type, ardop_quality_to_ack_type(100));
			assert_int_equal(l.state, expected[settled]);
		}
		/* An ACK is an answer: nothing may repeat it. */
		assert_int_equal(l.repeat_deadline, 0);
		ardop_link_input in = data_frame(0x4C, bytes, sizeof(bytes), 90);
		size_t n = ardop_link_step(&l, &in, 9000, acts, 8);
		if (settled == 0)
			assert_non_null(find_action(acts, n, ARDOP_ACT_DELIVER_DATA));
	}
}

/* A station may take the link only to send its ID, and then go idle. Data waiting
 * here must still get the link back, though no data frame has come. */
static void test_idle_after_turnover_can_be_broken(void **state)
{
	(void)state;

	ardop_link l;
	iss_idle(&l);
	ardop_action acts[8];
	const uint8_t bytes[] = {1, 2, 3};
	ardop_link_input in = rx_frame(ARDOP_FT_BREAK);
	(void)ardop_link_step(&l, &in, 500, acts, 8);
	assert_int_equal(l.state, ARDOP_LINK_IRS_FROM_ISS);
	in = host_send(bytes, sizeof(bytes));
	(void)ardop_link_step(&l, &in, 600, acts, 8);

	in = rx_frame(ARDOP_FT_IDLE);
	size_t n = ardop_link_step(&l, &in, 1000, acts, 8);
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ARDOP_FT_BREAK);
	assert_int_equal(l.state, ARDOP_LINK_IRS_TO_ISS);
}

/* The ACK that completes the handshake can be lost. If the other station already
 * wants the link, its BREAK says that it had our ConAck. */
static void test_break_completes_handshake(void **state)
{
	(void)state;

	ardop_link l;
	iss_to_con_ack(&l);
	ardop_action acts[8];
	ardop_link_input in = rx_frame(ARDOP_FT_BREAK);
	size_t n = ardop_link_step(&l, &in, 400, acts, 8);
	const ardop_action *host = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
	assert_non_null(host);
	assert_memory_equal(host->data, "CONNECTED ", 10);
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ardop_quality_to_ack_type(100));
	assert_int_equal(l.state, ARDOP_LINK_IRS_FROM_ISS);

	/* The ConAck is not repeated on top of the new sender. */
	ardop_link_input none = {0};
	none.kind = ARDOP_IN_NONE;
	n = ardop_link_step(&l, &none, 40000, acts, 8);
	assert_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));
}

/* A data frame heard while we ask for the link means that our BREAK was missed.
 * It is answered with another BREAK, whether or not it could be read. */
static void test_data_is_answered_with_break(void **state)
{
	(void)state;

	ardop_link l;
	connected_as_irs(&l);
	l.tx_data = g_tx;
	l.tx_cap = sizeof(g_tx);
	const uint8_t bytes[] = {1, 2, 3};
	ardop_action acts[8];
	ardop_link_input in = host_send(bytes, sizeof(bytes));
	(void)ardop_link_step(&l, &in, 3000, acts, 8);
	in = rx_frame(ARDOP_FT_IDLE);
	(void)ardop_link_step(&l, &in, 4000, acts, 8);
	assert_int_equal(l.state, ARDOP_LINK_IRS_TO_ISS);

	for (int bad = 0; bad < 2; bad++) {
		in = data_frame(0x4C, bytes, sizeof(bytes), 90);
		if (bad)
			in.as.rx.kind = ARDOP_EV_FRAME_BAD;
		size_t n = ardop_link_step(&l, &in, 5000 + 1000 * (uint64_t)bad, acts, 8);
		const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
		assert_non_null(s);
		assert_int_equal(s->frame_type, ARDOP_FT_BREAK);
		assert_null(find_action(acts, n, ARDOP_ACT_DELIVER_DATA));
		assert_int_equal(l.state, ARDOP_LINK_IRS_TO_ISS);
	}
}

/* FASTSTART: the first data frame is midway up the ladder, and one NAK there
 * steps down. */
static void test_fast_start(void **state)
{
	(void)state;

	ardop_link l;
	iss_to_con_ack(&l);
	l.fast_start = true;
	static uint8_t big[2048];
	ardop_link_input q = host_send(big, sizeof(big));
	ardop_action acts[8];
	(void)ardop_link_step(&l, &q, 300, acts, 8);

	ardop_link_input in = dataack(90);
	size_t n = ardop_link_step(&l, &in, 400, acts, 8);
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, 0x60);   /* 4th of the 7 at 2000 Hz. */

	in = datanak(40);
	n = ardop_link_step(&l, &in, 500, acts, 8);
	s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, 0x50);
}

static size_t host_disconnect(ardop_link *l, uint64_t now, ardop_action *acts,
			      size_t max)
{
	ardop_link_input dc = {0};
	dc.kind = ARDOP_IN_HOST;
	dc.as.host.kind = ARDOP_CMD_DISCONNECT;
	return ardop_link_step(l, &dc, now, acts, max);
}

/*
 * While receiving, a disconnect waits for the sender to finish: a good data
 * frame still reaches the host, and DISC goes in place of the ACK. Frames heard
 * after that get DISC again, never an ACK that would keep the session going.
 */
static void test_host_disconnect_as_irs(void **state)
{
	(void)state;

	ardop_link l;
	connected_as_irs(&l);
	l.rs = &g_rs;
	ardop_action acts[8];
	size_t n = host_disconnect(&l, 3000, acts, 8);
	assert_int_equal(n, 0);

	const uint8_t payload[] = {1, 2, 3};
	ardop_link_input in = rx_frame(0x4C);
	in.as.rx.data = payload;
	in.as.rx.data_len = sizeof(payload);
	n = ardop_link_step(&l, &in, 20000, acts, 8);
	assert_non_null(find_action(acts, n, ARDOP_ACT_DELIVER_DATA));
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ARDOP_FT_DISC);

	/* The peer missed it and repeats: DISC again, no second delivery. */
	n = ardop_link_step(&l, &in, 40000, acts, 8);
	assert_null(find_action(acts, n, ARDOP_ACT_DELIVER_DATA));
	s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ARDOP_FT_DISC);

	in = rx_frame(ARDOP_FT_END);
	n = ardop_link_step(&l, &in, 60000, acts, 8);
	assert_string_equal((const char *)find_action(acts, n,
			    ARDOP_ACT_NOTIFY_HOST)->data, "DISCONNECTED");
	assert_int_equal(l.state, ARDOP_LINK_DISC);
	assert_int_equal(l.disc_repeat_count, 0);
	/* We ended it, so our ID goes at once. The peer sends its own later. */
	s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ARDOP_FT_ID);
}

/* The closing ID waits while the channel is busy, as the other station may be
 * sending its own, but not forever. A new call drops it: it names us anyway. */
static void test_closing_id_waits_for_channel(void **state)
{
	(void)state;

	const uint64_t second = 12000;
	const ardop_link_input none = {.kind = ARDOP_IN_NONE};
	ardop_action acts[8];
	for (int stuck = 0; stuck < 2; stuck++) {
		ardop_link l;
		iss_idle(&l);
		l.rs = &g_rs;
		const ardop_link_input disc = rx_frame(ARDOP_FT_DISC);
		(void)ardop_link_step(&l, &disc, second, acts, 8);
		l.channel_busy = true;
		size_t n = ardop_link_step(&l, &none, 13 * second, acts, 8);
		assert_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));
		if (!stuck)
			l.channel_busy = false;
		n = ardop_link_step(&l, &none, (stuck ? 14 : 13) * second, acts, 8);
		const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
		assert_non_null(s);
		assert_int_equal(s->frame_type, ARDOP_FT_ID);
	}

	ardop_link l;
	iss_idle(&l);
	l.rs = &g_rs;
	ardop_link_input in = rx_frame(ARDOP_FT_DISC);
	(void)ardop_link_step(&l, &in, second, acts, 8);
	in = (ardop_link_input){.kind = ARDOP_IN_HOST};
	in.as.host.kind = ARDOP_CMD_CONNECT;
	assert_int_equal(ardop_stationid_from_str("W1ABC", &in.as.host.target),
			 ARDOP_STATIONID_OK);
	(void)ardop_link_step(&l, &in, 2 * second, acts, 8);
	assert_int_equal(l.state, ARDOP_LINK_ISS_CON_REQ);
	assert_int_equal(l.final_id_deadline, 0);
}

/* A long session is identified every 9 minutes, only in our own turn, and what we
 * were about to send follows. While receiving we ask for the link to do it. */
static void test_id_in_long_session(void **state)
{
	(void)state;

	const uint64_t due = 541 * 12000;
	ardop_action acts[8];
	for (int queued = 0; queued < 2; queued++) {
		ardop_link l;
		if (queued)
			iss_sending(&l, 500);
		else
			iss_idle(&l);
		l.rs = &g_rs;
		ardop_link_input ack = dataack(90);
		size_t n = ardop_link_step(&l, &ack, due - 24000, acts, 8);
		const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
		assert_true(s == NULL || s->frame_type != ARDOP_FT_ID);

		n = ardop_link_step(&l, &ack, due, acts, 8);
		s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
		assert_non_null(s);
		assert_int_equal(s->frame_type, ARDOP_FT_ID);

		const ardop_link_input done = {.kind = ARDOP_IN_TX_DONE};
		n = ardop_link_step(&l, &done, due + 20000, acts, 8);
		s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
		assert_non_null(s);
		if (queued)
			assert_true(ardop_frame_is_data(s->frame_type));
		else
			assert_int_equal(s->frame_type, ARDOP_FT_IDLE);

		/* Once is enough. */
		n = ardop_link_step(&l, &ack, due + 60000, acts, 8);
		s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
		assert_true(s == NULL || s->frame_type != ARDOP_FT_ID);
	}

	ardop_link l;
	connected_as_irs(&l);
	l.rs = &g_rs;
	ardop_link_input in = rx_frame(ARDOP_FT_IDLE);
	size_t n = ardop_link_step(&l, &in, due, acts, 8);
	assert_int_equal(find_action(acts, n, ARDOP_ACT_SEND_FRAME)->frame_type,
			 ARDOP_FT_BREAK);
	in = dataack(90);
	n = ardop_link_step(&l, &in, due + 12000, acts, 8);
	assert_int_equal(find_action(acts, n, ARDOP_ACT_SEND_FRAME)->frame_type,
			 ARDOP_FT_ID);
}

/* While receiving from a sender that has vanished, DISC goes after 10 s. */
static void test_host_disconnect_quiet_peer(void **state)
{
	(void)state;

	ardop_link l;
	connected_as_irs(&l);
	ardop_action acts[8];
	(void)host_disconnect(&l, 3000, acts, 8);

	ardop_link_input none = {0};
	none.kind = ARDOP_IN_NONE;
	size_t n = ardop_link_step(&l, &none, 3000 + 119999, acts, 8);
	assert_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));
	n = ardop_link_step(&l, &none, 3000 + 120000, acts, 8);
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ARDOP_FT_DISC);
}

/*
 * Host DISCONNECT while sending: nothing goes out until the peer has answered
 * the outstanding frame, then DISC takes the place of the next one. When the
 * peer answers END, drop to DISC, tell the host DISCONNECTED and discard what
 * was not sent. Mirrors CheckForDisconnect + the END teardown.
 */
static void test_host_disconnect(void **state)
{
	(void)state;

	ardop_link l;
	iss_sending(&l, 40);   /* connected ISS. */

	ardop_action acts[8];
	size_t n = host_disconnect(&l, 1000, acts, 8);
	assert_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));

	ardop_link_input ack = dataack(90);
	n = ardop_link_step(&l, &ack, 1500, acts, 8);

	const ardop_action *notify = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
	assert_non_null(notify);
	assert_string_equal((const char *)notify->data,
			    "STATUS INITIATING ARQ DISCONNECT");
	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ARDOP_FT_DISC);

	/* Peer answers END. */
	ardop_link_input in = {0};
	in.kind = ARDOP_IN_RX;
	in.as.rx.kind = ARDOP_EV_FRAME_DECODED;
	in.as.rx.frame_type = ARDOP_FT_END;
	n = ardop_link_step(&l, &in, 2000, acts, 8);
	assert_true(told_host(acts, n, "DISCONNECTED"));
	assert_int_equal(l.state, ARDOP_LINK_DISC);
	assert_int_equal(l.tx_len, 0);
}

/* DISCONNECT while already disconnected is ignored. */
static void test_host_disconnect_ignored(void **state)
{
	(void)state;

	ardop_link l;
	ardop_link_init(&l);

	ardop_link_input dc = {0};
	dc.kind = ARDOP_IN_HOST;
	dc.as.host.kind = ARDOP_CMD_DISCONNECT;
	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &dc, 1000, acts, 8);

	assert_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));
	const ardop_action *notify = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
	assert_non_null(notify);
	assert_string_equal((const char *)notify->data, "DISCONNECT IGNORED");
}

/* A repeated DISC gives up (forces the disconnect) after five tries. */
static void test_host_disconnect_gives_up(void **state)
{
	(void)state;

	ardop_link l;
	iss_sending(&l, 40);

	ardop_link_input dc = {0};
	dc.kind = ARDOP_IN_HOST;
	dc.as.host.kind = ARDOP_CMD_DISCONNECT;
	ardop_action acts[8];
	(void)ardop_link_step(&l, &dc, 1000, acts, 8);

	/* Fire the repeat timer repeatedly; the fifth firing forces disconnect. */
	ardop_link_input none = {0};
	none.kind = ARDOP_IN_NONE;
	uint64_t t = 1000;
	int forced = 0;
	for (int i = 0; i < 6; i++) {
		t += 24000 + 1;   /* past each 2 s repeat interval. */
		size_t n = ardop_link_step(&l, &none, t, acts, 8);
		if (told_host(acts, n, "DISCONNECTED")) {
			forced = 1;
			break;
		}
	}
	assert_true(forced);
	assert_int_equal(l.state, ARDOP_LINK_DISC);
}

/* Host ABORT drops the link immediately and clears the queue. */
static void test_host_abort(void **state)
{
	(void)state;

	ardop_link l;
	iss_sending(&l, 100);
	assert_true(l.tx_len > 0);

	ardop_link_input ab = {0};
	ab.kind = ARDOP_IN_HOST;
	ab.as.host.kind = ARDOP_CMD_ABORT;
	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &ab, 1000, acts, 8);

	const ardop_action *notify = find_action(acts, n, ARDOP_ACT_NOTIFY_HOST);
	assert_non_null(notify);
	assert_string_equal((const char *)notify->data, "ABORT");
	assert_int_equal(l.state, ARDOP_LINK_DISC);
	assert_int_equal(l.tx_len, 0);
}

/*
 * Receive-only mode: SET_MODE switches it on while disconnected; then every
 * decoded frame's content is delivered to the host with a status line, and the
 * link never transmits (no ACK, no anything). Mirrors ProcessRXOFrame.
 */
static void test_rxo_mode(void **state)
{
	(void)state;

	ardop_link l;
	ardop_link_init(&l);

	ardop_link_input sm = {0};
	sm.kind = ARDOP_IN_HOST;
	sm.as.host.kind = ARDOP_CMD_SET_MODE;
	sm.as.host.arg = ARDOP_MODE_RXO;
	ardop_action acts[8];
	(void)ardop_link_step(&l, &sm, 0, acts, 8);
	assert_int_equal(l.mode, ARDOP_MODE_RXO);

	/* A data frame is delivered to the host, and nothing is transmitted. */
	const uint8_t payload[] = {0x11, 0x22, 0x33, 0x44};
	ardop_link_input in = data_frame(0x42, payload, sizeof(payload), 80);
	size_t n = ardop_link_step(&l, &in, 100, acts, 8);

	const ardop_action *d = find_action(acts, n, ARDOP_ACT_DELIVER_DATA);
	assert_non_null(d);
	assert_int_equal(d->data_len, sizeof(payload));
	assert_memory_equal(d->data, payload, sizeof(payload));
	assert_null(find_action(acts, n, ARDOP_ACT_SEND_FRAME));
	assert_int_equal(l.state, ARDOP_LINK_DISC);   /* never leaves DISC. */
}

/* Host SEND_ID transmits a station ID frame carrying our callsign and grid. */
static void test_send_id(void **state)
{
	(void)state;

	assert_true(ardop_rs_init(&g_rs, kRSLens,
				  (int)(sizeof kRSLens / sizeof kRSLens[0])));
	ardop_link l;
	ardop_link_init(&l);
	l.rs = &g_rs;
	assert_int_equal(ardop_stationid_from_str("N0CALL", &l.mycall),
			 ARDOP_STATIONID_OK);
	assert_int_equal(ardop_locator_from_str("EM79vr", &l.grid),
			 0);

	ardop_link_input in = {0};
	in.kind = ARDOP_IN_HOST;
	in.as.host.kind = ARDOP_CMD_SEND_ID;
	ardop_action acts[8];
	size_t n = ardop_link_step(&l, &in, 0, acts, 8);

	const ardop_action *s = find_action(acts, n, ARDOP_ACT_SEND_FRAME);
	assert_non_null(s);
	assert_int_equal(s->frame_type, ARDOP_FT_ID);
	assert_int_equal(s->data_len, 18);
	assert_int_equal(s->data[0], ARDOP_FT_ID);
	assert_int_equal(s->data[1], ARDOP_FT_ID ^ 0xFF);

	/* The 12 data bytes are our callsign then our grid. */
	ardop_stationid call;
	ardop_locator grid;
	assert_int_equal(ardop_stationid_from_bytes(s->data + 2, &call),
			 ARDOP_STATIONID_OK);
	assert_string_equal(call.str, "N0CALL");
	assert_int_equal(ardop_locator_from_bytes(s->data + 2 + ARDOP_PACKED6_SIZE,
						  &grid), 0);
	assert_string_equal(grid.grid, "EM79vr");
}

int main(void)
{
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(test_disc_discframe_sends_end),
		cmocka_unit_test(test_disc_ignores_other_frames),
		cmocka_unit_test(test_disc_conreq_accept),
		cmocka_unit_test(test_disc_conreq_reject_bw),
		cmocka_unit_test(test_disc_conreq_not_for_us),
		cmocka_unit_test(test_disc_conreq_not_listening),
		cmocka_unit_test(test_disc_ping_replies),
		cmocka_unit_test(test_disc_ping_not_answered),
		cmocka_unit_test(test_host_connect),
		cmocka_unit_test(test_host_connect_ignored_when_busy),
		cmocka_unit_test(test_unanswered_call_gives_up),
		cmocka_unit_test(test_iss_conreq_gets_conack),
		cmocka_unit_test(test_iss_conreq_rejected),
		cmocka_unit_test(test_irs_conack_completes),
		cmocka_unit_test(test_irs_data_deliver_and_dedup),
		cmocka_unit_test(test_irs_unreadable_repeat),
		cmocka_unit_test(test_irs_data_nak),
		cmocka_unit_test(test_host_send_data_queues),
		cmocka_unit_test(test_irs_breaks_to_send_by_default),
		cmocka_unit_test(test_iss_sends_first_data),
		cmocka_unit_test(test_idle_repeats_stop_after_break),
		cmocka_unit_test(test_iss_data_drain),
		cmocka_unit_test(test_iss_gearshift),
		cmocka_unit_test(test_timer_repeat_resends),
		cmocka_unit_test(test_timer_pending_timeout),
		cmocka_unit_test(test_idle_timeout),
		cmocka_unit_test(test_poor_link),
		cmocka_unit_test(test_disconnect_empties_buffer),
		cmocka_unit_test(test_idle_resumes_on_data),
		cmocka_unit_test(test_peer_disconnects),
		cmocka_unit_test(test_irs_reacks_repeated_conack),
		cmocka_unit_test(test_irs_answers_repeated_conreq),
		cmocka_unit_test(test_turnover_forgets_acked_type),
		cmocka_unit_test(test_repeated_break_is_acked),
		cmocka_unit_test(test_idle_after_turnover_can_be_broken),
		cmocka_unit_test(test_break_completes_handshake),
		cmocka_unit_test(test_data_is_answered_with_break),
		cmocka_unit_test(test_turnover_keeps_parity),
		cmocka_unit_test(test_fast_start),
		cmocka_unit_test(test_host_disconnect),
		cmocka_unit_test(test_host_disconnect_as_irs),
		cmocka_unit_test(test_closing_id_waits_for_channel),
		cmocka_unit_test(test_id_in_long_session),
		cmocka_unit_test(test_host_disconnect_quiet_peer),
		cmocka_unit_test(test_host_disconnect_ignored),
		cmocka_unit_test(test_host_disconnect_gives_up),
		cmocka_unit_test(test_host_abort),
		cmocka_unit_test(test_rxo_mode),
		cmocka_unit_test(test_send_id),
	};
	return cmocka_run_group_tests(tests, NULL, NULL);
}
