/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "shell/flrig.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shell/net.h"
#include "shell/sys.h"

/**
 * @file flrig.c
 * @brief flrig over XML-RPC (see flrig.h). Checked against flrig 2.0.04.
 */

/* flrig waits for the radio, for up to a second where it checks keying. */
#define CALL_TIMEOUT_MS 2000

struct ardop_flrig {
	char host[160];
	uint16_t port;
	ardop_socket sock;
	char radio[64];
	char data_mode[32];   /* the radio's USB data mode, or empty. */
	char buf[8192];       /* the last response. */
};

/* --- XML-RPC ---------------------------------------------------------------- */

size_t ardop_flrig_request(const char *method, const char *type,
			   const char *arg, char *out, size_t cap)
{
	char param[160] = "";
	int n = 0;
	if (type)
		n = snprintf(param, sizeof param,
			     "<params><param><value><%s>%s</%s></value></param>"
			     "</params>", type, arg, type);
	if (n < 0 || (size_t)n >= sizeof param)
		return 0;

	char xml[384];
	n = snprintf(xml, sizeof xml,
		     "<?xml version=\"1.0\"?>\r\n<methodCall><methodName>%s"
		     "</methodName>%s</methodCall>\r\n", method, param);
	if (n < 0 || (size_t)n >= sizeof xml)
		return 0;

	n = snprintf(out, cap,
		     "POST /RPC2 HTTP/1.1\r\nUser-Agent: ardopb\r\n"
		     "Host: 127.0.0.1\r\nContent-Type: text/xml\r\n"
		     "Content-length: %d\r\n\r\n%s", n, xml);
	return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

/* The value of Content-length, or -1. Header names are case-insensitive. */
static long content_length(const char *head, const char *end)
{
	static const char kName[] = "content-length:";
	for (const char *p = head; p < end; p++) {
		if (p[-1] != '\n')
			continue;
		size_t i = 0;
		while (kName[i] && (p[i] | ('A' <= p[i] && p[i] <= 'Z' ? 32 : 0))
					   == kName[i])
			i++;
		if (!kName[i])
			return strtol(p + i, NULL, 10);
	}
	return -1;
}

ardop_flrig_status ardop_flrig_response(const char *buf, size_t n,
					const char **body)
{
	const char *end = strstr(buf, "\r\n\r\n");
	if (!end)
		return ARDOP_FLRIG_INCOMPLETE;
	if (strncmp(buf, "HTTP/1.", 7) != 0 || strncmp(buf + 8, " 200", 4) != 0)
		return ARDOP_FLRIG_BAD;
	long len = content_length(buf + 8, end);
	if (len < 0)
		return ARDOP_FLRIG_BAD;
	*body = end + 4;
	if (n - (size_t)(*body - buf) < (size_t)len)
		return ARDOP_FLRIG_INCOMPLETE;
	return strstr(*body, "<fault>") ? ARDOP_FLRIG_BAD : ARDOP_FLRIG_OK;
}

bool ardop_flrig_next_value(const char **xml, char *out, size_t cap)
{
	const char *p = *xml;
	for (;;) {
		p = strstr(p, "<value>");
		if (!p)
			return false;
		p += strlen("<value>");
		if (strncmp(p, "<array>", 7) != 0)
			break;   /* a list: its first element is next. */
	}
	if (*p == '<' && p[1] != '/') {   /* <i4>, <double>, <string> */
		p = strchr(p, '>');
		if (!p)
			return false;
		p++;
	}
	size_t n = strcspn(p, "<");
	*xml = p + n;
	if (n >= cap)
		n = cap - 1;
	memcpy(out, p, n);
	out[n] = '\0';
	return true;
}

/* --- calls ------------------------------------------------------------------ */

static bool send_all(ardop_flrig *f, const char *req, size_t n, uint64_t deadline)
{
	size_t off = 0;
	while (off < n) {
		size_t moved = 0;
		ardop_net_status s = ardop_net_send(f->sock, req + off, n - off,
						    &moved);
		if (s == ARDOP_NET_AGAIN && ardop_mono_ms() <= deadline)
			ardop_sleep_ms(2);
		else if (s != ARDOP_NET_OK)
			return false;
		off += moved;
	}
	return true;
}

enum outcome { ANSWERED, REFUSED, NO_ANSWER, DISCONNECTED };

static enum outcome call_once(ardop_flrig *f, const char *req, size_t n,
			      const char **body)
{
	uint64_t deadline = ardop_mono_ms() + CALL_TIMEOUT_MS;
	if (!ardop_net_valid(f->sock)) {
		f->sock = ardop_net_connect(f->host, f->port);
		if (!ardop_net_valid(f->sock)
		    || !ardop_net_set_nonblock(f->sock))
			return DISCONNECTED;
	}
	if (!send_all(f, req, n, deadline))
		return DISCONNECTED;

	size_t len = 0;
	while (ardop_mono_ms() <= deadline) {
		size_t got = 0;
		ardop_net_status s = ardop_net_recv(f->sock, f->buf + len,
						    sizeof f->buf - 1 - len,
						    &got);
		if (s == ARDOP_NET_CLOSED || s == ARDOP_NET_ERROR)
			return DISCONNECTED;
		if (got == 0) {
			ardop_sleep_ms(2);
			continue;
		}
		len += got;
		f->buf[len] = '\0';
		ardop_flrig_status r = ardop_flrig_response(f->buf, len, body);
		if (r == ARDOP_FLRIG_OK)
			return ANSWERED;
		if (r == ARDOP_FLRIG_BAD || len == sizeof f->buf - 1)
			return REFUSED;
	}
	return NO_ANSWER;
}

/* Make one call. @return the response's XML, or NULL if it failed. */
static const char *call(ardop_flrig *f, const char *method, const char *type,
			const char *arg)
{
	char req[768];
	size_t n = ardop_flrig_request(method, type, arg, req, sizeof req);
	if (n == 0)
		return NULL;

	const char *body = NULL;
	enum outcome o = call_once(f, req, n, &body);
	if (o == DISCONNECTED) {
		/* flrig may have been restarted since the last call. */
		ardop_net_close(&f->sock);
		o = call_once(f, req, n, &body);
	}
	if (o == ANSWERED)
		return body;
	/* Whatever arrives late on this connection answers the wrong call. */
	ardop_net_close(&f->sock);
	return NULL;
}

/*
 * The radio's name. Empty when flrig is running with no radio on line: the check
 * that matters, because flrig then reports a made-up frequency and accepts every
 * command without doing anything.
 */
static bool read_radio(ardop_flrig *f)
{
	const char *xml = call(f, "rig.get_xcvr", NULL, NULL);
	return xml && ardop_flrig_next_value(&xml, f->radio, sizeof f->radio)
	       && f->radio[0];
}

/* What different makers call USB with data, as flrig names them. */
static bool is_data_mode(const char *mode)
{
	static const char *const kNames[] = {
		"USB-D", "USB-D1", "DATA-U", "DATA-USB", "D-USB", "DIGU",
		"DIGI-U", "PKT-U", "PKT(U)", "PKTUSB",
	};
	for (size_t i = 0; i < sizeof kNames / sizeof kNames[0]; i++)
		if (!strcmp(mode, kNames[i]))
			return true;
	return false;
}

static void find_data_mode(ardop_flrig *f)
{
	const char *xml = call(f, "rig.get_modes", NULL, NULL);
	char mode[sizeof f->data_mode];
	while (xml && ardop_flrig_next_value(&xml, mode, sizeof mode)) {
		if (is_data_mode(mode)) {
			memcpy(f->data_mode, mode, sizeof mode);
			return;
		}
	}
}

ardop_flrig *ardop_flrig_open(const char *host, uint16_t port)
{
	ardop_flrig *f = calloc(1, sizeof *f);
	if (!f)
		return NULL;
	snprintf(f->host, sizeof f->host, "%s", host);
	f->port = port;
	f->sock = ARDOP_SOCKET_INVALID;

	if (!call(f, "main.get_version", NULL, NULL)) {
		fprintf(stderr, "ptt: no answer from flrig at %s:%u; is it "
			"running?\n", host, (unsigned)port);
		ardop_flrig_close(f);
		return NULL;
	}
	if (!read_radio(f)) {
		fprintf(stderr, "ptt: flrig is running but has no radio "
			"connected\n");
		ardop_flrig_close(f);
		return NULL;
	}
	find_data_mode(f);
	return f;
}

const char *ardop_flrig_radio(const ardop_flrig *f)
{
	return f->radio;
}

bool ardop_flrig_set_ptt(ardop_flrig *f, bool key)
{
	const char *arg = key ? "1" : "0";
	/* flrig calls the fast form deprecated, but the plain one waits a full
	 * second when flrig is set up to key the radio and not to ask whether it
	 * is keyed, and an ARQ reply cannot be a second late. */
	if (!call(f, "rig.set_ptt_fast", "i4", arg)
	    && !call(f, "rig.set_ptt", "i4", arg))
		return false;
	/* With no radio on line flrig accepts the command and does nothing. */
	return read_radio(f);
}

uint64_t ardop_flrig_get_freq(ardop_flrig *f)
{
	if (!read_radio(f))
		return 0;
	const char *xml = call(f, "rig.get_vfo", NULL, NULL);
	char text[32];
	if (!xml || !ardop_flrig_next_value(&xml, text, sizeof text))
		return 0;
	return strtoull(text, NULL, 10);
}

bool ardop_flrig_set_freq(ardop_flrig *f, uint64_t hz)
{
	char arg[32];
	snprintf(arg, sizeof arg, "%" PRIu64, hz);
	/* The verifying form: after the plain one flrig reports the frequency it
	 * was asked for, whatever the radio did. */
	if (!read_radio(f) || !call(f, "rig.set_verify_vfo", "double", arg))
		return false;
	uint64_t now_hz = ardop_flrig_get_freq(f);
	/* Some radios round to 10 Hz. */
	if (now_hz == 0 || (now_hz > hz ? now_hz - hz : hz - now_hz) >= 10)
		return false;

	if (f->data_mode[0]) {
		char now[sizeof f->data_mode] = "";
		const char *xml = call(f, "rig.get_mode", NULL, NULL);
		if (xml)
			(void)ardop_flrig_next_value(&xml, now, sizeof now);
		if (strcmp(now, f->data_mode) != 0)
			(void)call(f, "rig.set_mode", "string", f->data_mode);
	}
	return true;
}

void ardop_flrig_close(ardop_flrig *f)
{
	if (!f)
		return;
	ardop_net_close(&f->sock);
	free(f);
}
