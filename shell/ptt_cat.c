/* SPDX-License-Identifier: MIT */
#include "shell/ptt_cat.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

/**
 * @file ptt_cat.c
 * @brief CAT keying commands (see ptt_cat.h). Pure; no device, no I/O.
 */

/* CI-V framing, from Icom's CI-V reference guide. */
#define CIV_PREAMBLE 0xFEu
#define CIV_END      0xFDu
#define CIV_CTRL     0xE0u   /* this controller's address */
#define CIV_CMD_PTT  0x1Cu
#define CIV_SUB_PTT  0x00u
#define CIV_CMD_RD_FREQ  0x03u
#define CIV_CMD_SET_FREQ 0x05u
#define CIV_CMD_SEL_MODE 0x26u   /* mode, data mode and filter together */
#define CIV_FREQ_BYTES   5       /* ten BCD digits, least significant first */
#define CIV_OK       0xFBu
#define CIV_NG       0xFAu

size_t ardop_cat_frame(ardop_cat_family family, uint8_t addr, bool key,
		       uint8_t *out, size_t cap)
{
	switch (family) {
	case ARDOP_CAT_CIV: {
		const uint8_t f[8] = {
			CIV_PREAMBLE, CIV_PREAMBLE, addr, CIV_CTRL,
			CIV_CMD_PTT, CIV_SUB_PTT, key ? 0x01u : 0x00u, CIV_END,
		};
		if (cap < sizeof f)
			return 0;
		memcpy(out, f, sizeof f);
		return sizeof f;
	}
	case ARDOP_CAT_KENWOOD: {
		const char *s = key ? "TX;" : "RX;";
		size_t n = strlen(s);
		if (cap < n)
			return 0;
		memcpy(out, s, n);
		return n;
	}
	case ARDOP_CAT_YAESU: {
		const char *s = key ? "TX1;" : "TX0;";
		size_t n = strlen(s);
		if (cap < n)
			return 0;
		memcpy(out, s, n);
		return n;
	}
	}
	return 0;
}

bool ardop_cat_is_acknowledged(ardop_cat_family family)
{
	/* Kenwood's TX;/RX; are set-only, and Yaesu answers a set command only
	 * to refuse it, so a missing reply there proves nothing about the link.
	 * Named rather than silently treated as success. */
	return family == ARDOP_CAT_CIV;
}

/*
 * A CI-V reply. The frame is
 *
 *     FE FE <to> <from> <code> FD
 *
 * and the code is FB for accepted or FA for refused. Anything else complete is
 * ignored -- which matters, because a rig with transceive enabled echoes our own
 * command back, and a reader that took the echo for the answer would report
 * success before the radio had even parsed the request.
 */
static ardop_cat_reply parse_civ(uint8_t addr, const uint8_t *buf, size_t n,
				 size_t *consumed)
{
	*consumed = 0;

	/* Resynchronise: skip anything before a preamble pair. */
	size_t start = 0;
	while (start + 1 < n &&
	       !(buf[start] == CIV_PREAMBLE && buf[start + 1] == CIV_PREAMBLE))
		start++;
	if (start + 1 >= n)
		return ARDOP_CAT_INCOMPLETE;

	size_t end = start;
	while (end < n && buf[end] != CIV_END)
		end++;
	if (end >= n)
		return ARDOP_CAT_INCOMPLETE;

	*consumed = end + 1;

	/* FE FE to from code FD is the shortest useful frame. */
	size_t len = end + 1 - start;
	if (len < 6)
		return ARDOP_CAT_IGNORE;

	uint8_t to = buf[start + 2];
	uint8_t from = buf[start + 3];
	uint8_t code = buf[start + 4];

	/* Addressed to this controller, and from the rig we asked -- unless we
	 * are broadcasting, in which case any rig answering is ours. */
	if (to != CIV_CTRL)
		return ARDOP_CAT_IGNORE;
	if (addr != ARDOP_CIV_DEFAULT_ADDR && from != addr)
		return ARDOP_CAT_IGNORE;

	if (code == CIV_OK)
		return ARDOP_CAT_ACK;
	if (code == CIV_NG)
		return ARDOP_CAT_NAK;
	return ARDOP_CAT_IGNORE;
}

ardop_cat_reply ardop_cat_parse_reply(ardop_cat_family family, uint8_t addr,
				      const uint8_t *buf, size_t n,
				      size_t *consumed)
{
	size_t dummy = 0;
	if (!consumed)
		consumed = &dummy;
	*consumed = 0;

	switch (family) {
	case ARDOP_CAT_CIV:
		return parse_civ(addr, buf, n, consumed);

	case ARDOP_CAT_KENWOOD:
		/* Nothing comes back. Anything that does is unsolicited. */
		*consumed = n;
		return ARDOP_CAT_ACK;

	case ARDOP_CAT_YAESU: {
		/* Yaesu answers a *failed* set command with "?;" and says nothing
		 * on success, so silence is the good case and the only thing to
		 * look for is the complaint. */
		for (size_t i = 0; i + 1 < n; i++) {
			if (buf[i] == '?' && buf[i + 1] == ';') {
				*consumed = i + 2;
				return ARDOP_CAT_NAK;
			}
		}
		*consumed = n;
		return ARDOP_CAT_ACK;
	}
	}
	return ARDOP_CAT_IGNORE;
}

/* --- frequency ------------------------------------------------------------- */

static size_t put(const void *src, size_t n, uint8_t *out, size_t cap)
{
	if (n > cap)
		return 0;
	memcpy(out, src, n);
	return n;
}

size_t ardop_cat_get_freq_frame(ardop_cat_family family, uint8_t addr,
				uint8_t *out, size_t cap)
{
	if (family == ARDOP_CAT_CIV) {
		const uint8_t f[] = {CIV_PREAMBLE, CIV_PREAMBLE, addr, CIV_CTRL,
				     CIV_CMD_RD_FREQ, CIV_END};
		return put(f, sizeof f, out, cap);
	}
	return put("FA;", 3, out, cap);
}

size_t ardop_cat_set_freq_frame(ardop_cat_family family, uint8_t addr,
				uint64_t hz, unsigned digits, uint8_t *out,
				size_t cap)
{
	if (family == ARDOP_CAT_CIV) {
		uint8_t f[6 + CIV_FREQ_BYTES] = {CIV_PREAMBLE, CIV_PREAMBLE,
						 addr, CIV_CTRL,
						 CIV_CMD_SET_FREQ};
		for (size_t i = 0; i < CIV_FREQ_BYTES; i++) {
			f[5 + i] = (uint8_t)(hz % 10 | (hz / 10 % 10) << 4);
			hz /= 100;
		}
		f[5 + CIV_FREQ_BYTES] = CIV_END;
		return hz ? 0 : put(f, sizeof f, out, cap);
	}

	char s[32];
	int n = snprintf(s, sizeof s, "FA%0*" PRIu64 ";", (int)digits, hz);
	if (digits == 0 || n != (int)digits + 3)
		return 0;   /* does not fit the radio's format. */
	return put(s, (size_t)n, out, cap);
}

size_t ardop_cat_usb_data_frame(ardop_cat_family family, uint8_t addr,
				uint8_t *out, size_t cap)
{
	if (family != ARDOP_CAT_CIV)
		return 0;
	/* Selected VFO, USB, data mode on, filter 1 (the widest by default). */
	const uint8_t f[] = {CIV_PREAMBLE, CIV_PREAMBLE, addr, CIV_CTRL,
			     CIV_CMD_SEL_MODE, 0x00, 0x01, 0x01, 0x01, CIV_END};
	return put(f, sizeof f, out, cap);
}

static ardop_cat_reply parse_civ_freq(uint8_t addr, const uint8_t *buf,
				      size_t n, size_t *consumed,
				      ardop_cat_freq *f)
{
	/* Framing, addressing and refusal are the same as for any reply; what it
	 * calls a frame to ignore may be the one wanted here. */
	ardop_cat_reply r = parse_civ(addr, buf, n, consumed);
	if (r == ARDOP_CAT_ACK)
		return ARDOP_CAT_IGNORE;   /* a late answer to something else. */
	if (r != ARDOP_CAT_IGNORE)
		return r;

	/* FE FE E0 <rig> 03 <five bytes> FD */
	const size_t len = 6 + CIV_FREQ_BYTES;
	if (*consumed < len)
		return ARDOP_CAT_IGNORE;
	const uint8_t *p = buf + *consumed - len;
	if (p[0] != CIV_PREAMBLE || p[1] != CIV_PREAMBLE || p[2] != CIV_CTRL
	    || (addr != ARDOP_CIV_DEFAULT_ADDR && p[3] != addr)
	    || p[4] != CIV_CMD_RD_FREQ)
		return ARDOP_CAT_IGNORE;

	uint64_t hz = 0;
	for (size_t i = CIV_FREQ_BYTES; i-- > 0;) {
		uint8_t hi = p[5 + i] >> 4, lo = p[5 + i] & 0x0Fu;
		if (hi > 9 || lo > 9)
			return ARDOP_CAT_IGNORE;
		hz = hz * 100 + hi * 10u + lo;
	}
	f->hz = hz;
	f->addr = p[3];
	return ARDOP_CAT_ACK;
}

ardop_cat_reply ardop_cat_parse_freq(ardop_cat_family family, uint8_t addr,
				     const uint8_t *buf, size_t n,
				     size_t *consumed, ardop_cat_freq *f)
{
	*f = (ardop_cat_freq){0};
	*consumed = 0;
	if (family == ARDOP_CAT_CIV)
		return parse_civ_freq(addr, buf, n, consumed, f);

	const uint8_t *end = n ? memchr(buf, ';', n) : NULL;
	if (!end)
		return ARDOP_CAT_INCOMPLETE;
	size_t len = (size_t)(end - buf);
	*consumed = len + 1;
	if (len == 1 && buf[0] == '?')
		return ARDOP_CAT_NAK;
	if (len < 3 || len > 2 + 12 || buf[0] != 'F' || buf[1] != 'A')
		return ARDOP_CAT_IGNORE;
	for (size_t i = 2; i < len; i++) {
		if (buf[i] < '0' || buf[i] > '9')
			return ARDOP_CAT_IGNORE;
		f->hz = f->hz * 10 + (uint64_t)(buf[i] - '0');
	}
	f->digits = (unsigned)(len - 2);
	return ARDOP_CAT_ACK;
}

const char *ardop_cat_family_str(ardop_cat_family family)
{
	switch (family) {
	case ARDOP_CAT_CIV:     return "civ";
	case ARDOP_CAT_KENWOOD: return "kenwood";
	case ARDOP_CAT_YAESU:   return "yaesu";
	}
	return "unknown";
}

bool ardop_cat_family_from_str(const char *s, ardop_cat_family *out)
{
	if (!s)
		return false;
	if (strcmp(s, "civ") == 0 || strcmp(s, "icom") == 0 ||
	    strcmp(s, "xiegu") == 0) {
		*out = ARDOP_CAT_CIV;
		return true;
	}
	if (strcmp(s, "kenwood") == 0) {
		*out = ARDOP_CAT_KENWOOD;
		return true;
	}
	if (strcmp(s, "yaesu") == 0) {
		*out = ARDOP_CAT_YAESU;
		return true;
	}
	return false;
}
