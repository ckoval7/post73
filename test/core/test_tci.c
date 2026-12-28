/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <setjmp.h>
#include <string.h>
#include <cmocka.h>

#include "setup.h"

#include "shell/rigctl_tcp.h"
#include "shell/tci_proto.h"

/*
 * The TCI wire format and the rigctld answers: everything about them that needs
 * no socket. `make test-tci` runs the whole path against a mock server.
 */

static void test_ws_parse_lengths(void **state)
{
	(void)state;
	static const size_t sizes[] = {0, 1, 125, 126, 1088, 65535, 65536};
	static uint8_t buf[65536 + 10];
	for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
		size_t n = sizes[i], h = 2;
		buf[0] = 0x82;
		if (n < 126) {
			buf[1] = (uint8_t)n;
		} else if (n < 65536) {
			buf[1] = 126;
			buf[2] = (uint8_t)(n >> 8);
			buf[3] = (uint8_t)(n & 0xFF);
			h = 4;
		} else {
			memset(buf + 1, 0, 9);
			buf[1] = 127;
			buf[7] = (uint8_t)(n >> 16);
			h = 10;
		}
		ardop_ws_frame f;
		assert_int_equal(ardop_ws_parse(buf, h + n, 1u << 20, &f),
				 ARDOP_WS_FRAME_OK);
		assert_int_equal(f.opcode, ARDOP_WS_BINARY);
		assert_true(f.fin);
		assert_int_equal(f.header_len, h);
		assert_int_equal(f.payload_len, n);
		for (size_t cut = 0; cut < h; cut++)
			assert_int_equal(ardop_ws_parse(buf, cut, 1u << 20, &f),
					 ARDOP_WS_FRAME_MORE);
		if (n > 0)
			assert_int_equal(ardop_ws_parse(buf, h + n - 1,
							1u << 20, &f),
					 ARDOP_WS_FRAME_MORE);
	}
}

static void test_ws_parse_refuses(void **state)
{
	(void)state;
	ardop_ws_frame f;
	const uint8_t masked[] = {0x81, 0x81, 1, 2, 3, 4, 5};
	assert_int_equal(ardop_ws_parse(masked, sizeof masked, 100, &f),
			 ARDOP_WS_FRAME_BAD);
	/* Refused on the length alone, before waiting for the bytes. */
	const uint8_t huge[] = {0x82, 127, 0xFF, 0xFF, 0xFF, 0xFF,
				0xFF, 0xFF, 0xFF, 0xFF};
	assert_int_equal(ardop_ws_parse(huge, sizeof huge, 1u << 20, &f),
			 ARDOP_WS_FRAME_BAD);
}

static void test_ws_seal(void **state)
{
	(void)state;
	/* The masked "Hello" of RFC 6455 section 5.7. */
	uint8_t head[ARDOP_WS_HEADER_MAX];
	uint8_t p[] = {'H', 'e', 'l', 'l', 'o'};
	const uint8_t want_head[] = {0x81, 0x85, 0x37, 0xfa, 0x21, 0x3d};
	const uint8_t want[] = {0x7f, 0x9f, 0x4d, 0x51, 0x58};
	assert_int_equal(ardop_ws_seal(ARDOP_WS_TEXT, 0x3d21fa37u, head, p,
				       sizeof p), sizeof want_head);
	assert_memory_equal(head, want_head, sizeof want_head);
	assert_memory_equal(p, want, sizeof want);
}

static void test_header(void **state)
{
	(void)state;
	ardop_tci_header h = {.receiver = 1, .sample_rate = 12000,
			      .format = ARDOP_TCI_FLOAT32, .length = 256,
			      .type = ARDOP_TCI_TX_CHRONO, .channels = 1};
	uint8_t buf[ARDOP_TCI_HEADER_LEN];
	ardop_tci_header_put(buf, &h);
	assert_int_equal(buf[4], 0xE0);
	assert_int_equal(buf[5], 0x2E);
	assert_int_equal(buf[21], 1);

	ardop_tci_header g;
	assert_true(ardop_tci_header_get(buf, sizeof buf, &g));
	assert_memory_equal(&g, &h, sizeof g);
	assert_false(ardop_tci_header_get(buf, sizeof buf - 1, &g));

	buf[28] = 0;
	assert_true(ardop_tci_header_get(buf, sizeof buf, &g));
	assert_int_equal(g.channels, 2);
	buf[28] = 3;
	assert_false(ardop_tci_header_get(buf, sizeof buf, &g));
}

static void test_samples(void **state)
{
	(void)state;
	const int16_t in[] = {0, 1, -1, 12345, 32767, -32768};
	uint8_t wire[6 * 2 * 4];
	int16_t out[6];
	for (uint32_t ch = 1; ch <= 2; ch++) {
		ardop_tci_header h = {.length = 6 * ch, .channels = ch};
		ardop_tci_tx_samples(in, 6, ch, wire);
		assert_int_equal(ardop_tci_rx_samples(&h, wire, 6 * ch * 4, out,
						      6), 6);
		assert_memory_equal(out, in, sizeof in);
		/* A payload shorter than the header claims. */
		assert_int_equal(ardop_tci_rx_samples(&h, wire, 2 * ch * 4, out,
						      6), 2);
	}

	const float odd[] = {4.0f, -4.0f, 0.0f};
	memcpy(wire, odd, sizeof odd);
	memset(wire + 8, 0xFF, 4);   /* NaN */
	ardop_tci_header h = {.length = 3, .channels = 1};
	assert_int_equal(ardop_tci_rx_samples(&h, wire, 12, out, 6), 3);
	assert_int_equal(out[0], 32767);
	assert_int_equal(out[1], -32768);
	assert_int_equal(out[2], 0);
}

static void test_commands(void **state)
{
	(void)state;
	char text[] = "VFO:0, 1 ,14105000;ready;;\r\n stop";
	char *cur = text;
	ardop_tci_cmd c;
	assert_true(ardop_tci_next_cmd(&cur, &c));
	assert_string_equal(c.name, "vfo");
	assert_int_equal(c.nargs, 3);
	assert_string_equal(c.arg[1], "1");
	assert_string_equal(c.arg[2], "14105000");
	assert_true(ardop_tci_next_cmd(&cur, &c));
	assert_string_equal(c.name, "ready");
	assert_int_equal(c.nargs, 0);
	assert_true(ardop_tci_next_cmd(&cur, &c));
	assert_string_equal(c.name, "stop");
	assert_false(ardop_tci_next_cmd(&cur, &c));
}

static uint64_t the_freq;
static uint64_t get_freq(void *ctx) { (void)ctx; return the_freq; }
static bool keyed;
static bool get_ptt(void *ctx) { (void)ctx; return keyed; }
static bool set_ptt(void *ctx, bool key)
{
	(void)ctx;
	keyed = key;
	return true;
}
static bool set_freq(void *ctx, uint64_t hz)
{
	(void)ctx;
	the_freq = hz;
	return true;
}

static void test_rigctl(void **state)
{
	(void)state;
	const ardop_rigctl_ops ops = {.get_freq = get_freq,
				      .set_freq = set_freq,
				      .get_ptt = get_ptt};
	static const struct { const char *ask, *reply; } t[] = {
		{"f", "RPRT -6\n"},             /* not known yet */
		{"\\set_freq 7103500", "RPRT 0\n"},
		{"\\get_freq", "7103500\n"},
		{"F 14105000.000000", "RPRT 0\n"},
		{"f", "14105000\n"},
		{"F", "RPRT -1\n"},
		{"F -5", "RPRT -1\n"},
		{"F nan", "RPRT -1\n"},
		{"F 7e6x", "RPRT -1\n"},
		{"f", "14105000\n"},
		{"t", "1\n"},
		{"T 1", "RPRT -11\n"},
		{"", "RPRT -1\n"},
		{"averyveryveryverylongcommandname 1", "RPRT -1\n"},
	};
	the_freq = 0;
	keyed = true;
	for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
		char out[80];
		size_t n = ardop_rigctl_answer(&ops, t[i].ask, out, sizeof out);
		assert_string_equal(out, t[i].reply);
		assert_int_equal(n, strlen(t[i].reply));
	}
}

static void test_rigctl_keying(void **state)
{
	(void)state;
	const ardop_rigctl_ops ops = {.get_freq = get_freq,
				      .set_freq = set_freq,
				      .get_ptt = get_ptt,
				      .set_ptt = set_ptt};
	static const struct { const char *ask, *reply; bool want_keyed; } t[] = {
		{"\\set_ptt 1", "RPRT 0\n", true},
		{"t", "1\n", true},
		{"T 0", "RPRT 0\n", false},
		{"T 3", "RPRT 0\n", true},
		{"T", "RPRT -1\n", true},
		{"T 10", "RPRT -1\n", true},
		{"T x", "RPRT -1\n", true},
		{"\\set_ptt 0", "RPRT 0\n", false},
	};
	keyed = false;
	for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
		char out[80];
		(void)ardop_rigctl_answer(&ops, t[i].ask, out, sizeof out);
		assert_string_equal(out, t[i].reply);
		assert_int_equal(keyed, t[i].want_keyed);
	}
}

int main(void)
{
	ardop_test_setup();
	const struct CMUnitTest tests[] = {
		cmocka_unit_test(test_ws_parse_lengths),
		cmocka_unit_test(test_ws_parse_refuses),
		cmocka_unit_test(test_ws_seal),
		cmocka_unit_test(test_header),
		cmocka_unit_test(test_samples),
		cmocka_unit_test(test_commands),
		cmocka_unit_test(test_rigctl),
		cmocka_unit_test(test_rigctl_keying),
	};
	return cmocka_run_group_tests(tests, NULL, NULL);
}
