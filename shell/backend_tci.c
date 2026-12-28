/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "shell/backend_tci.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shell/net.h"
#include "shell/ring.h"
#include "shell/sys.h"
#include "shell/tci_proto.h"

#include "modem/modulate.h"   /* ARDOP_MOD_SAMPLE_RATE */

/**
 * @file backend_tci.c
 * @brief The TCI backend (see backend_tci.h).
 *
 * ## Transmit is pulled, not pushed
 *
 * While keyed, the server sends TX_CHRONO frames, each asking for a number of
 * samples, and it paces them by what its transmitter consumes. That is the
 * clock: write_audio blocks until enough has been asked for. A request that
 * arrives before the modem has produced enough audio waits in `pending`; it is
 * never padded, because silence in the middle of a frame destroys the frame.
 *
 * ## The end of a transmission
 *
 * `trx:0,false` makes the server drop whatever it has queued, so unkeying as
 * soon as the last sample is *sent* would cut the end of every frame. The
 * server does not report its queue, so it is modelled: audio plays in real
 * time from when it was sent, or from the end of what was sent before it,
 * whichever is later. `playout_end` is when the last sample leaves the queue.
 */

#define RATE ARDOP_MOD_SAMPLE_RATE   /* 12000, which TCI offers natively. */

/* Values per audio packet: 21 ms. TCI allows 100 to 2048. */
#define PACKET 256u
/* Samples per driver-loop iteration. */
#define BLOCK 480u

/* How much transmit audio the server keeps queued, 50 to 500. It is what rides
 * out a pause in this process. It does not delay unkeying: the queue is only
 * filled ahead of time, and playout_end tracks when it empties. */
#define TX_BUFFER_MS 250u

#define OPEN_TIMEOUT_MS 5000u
#define RX_LOST_MS 3000u
#define TX_STALL_MS 5000u
#define SEND_TIMEOUT_MS 2000u

#define RX_RING (RATE * 10u)
#define TX_RING 2048u
/* Transmit samples to have in hand before answering the first request, so that
 * the start of an over is not sent one packet at a time. 85 ms. */
#define TX_PRIME 1024u
#define MAX_PENDING 64u

/* Some servers can be set to stream raw IQ to every client. Those frames are
 * skipped, but they have to fit in order to be skipped. */
#define WS_MAX (1u << 20)
#define TX_VALUES_MAX 4096u

struct ardop_tci_backend {
	ardop_socket sock;
	ardop_fault fault;
	bool ready;            /**< The server finished its opening burst. */
	bool keyed;
	bool primed;           /**< TX_PRIME reached in this over. */
	bool flushing;         /**< Unkeying: pad requests out with silence. */
	bool rx_started;
	bool no_audio;
	unsigned tail_ms;
	uint64_t last_rx_ms;
	uint64_t opened_ms;
	bool warned_no_rx;
	uint64_t freq;
	uint32_t mask;

	ardop_ring rx, tx;
	int16_t rx_store[RX_RING];
	int16_t tx_store[TX_RING];

	ardop_tci_header pending[MAX_PENDING];
	size_t npending;
	double playout_end;    /**< ardop_mono_ms() terms. */

	size_t in_len;
	uint8_t in[WS_MAX + ARDOP_WS_HEADER_MAX];
};

static void lose(ardop_tci_backend *b, ardop_fault f, const char *why)
{
	if (b->fault != ARDOP_FAULT_NONE)
		return;
	fprintf(stderr, "tci: %s\n", why);
	b->fault = f;
}

/* --- sending --------------------------------------------------------------- */

static bool send_all(ardop_tci_backend *b, const uint8_t *p, size_t n)
{
	uint64_t deadline = ardop_mono_ms() + SEND_TIMEOUT_MS;
	while (n > 0) {
		size_t moved = 0;
		ardop_net_status s = ardop_net_send(b->sock, p, n, &moved);
		p += moved;
		n -= moved;
		if (s != ARDOP_NET_OK && s != ARDOP_NET_AGAIN) {
			lose(b, ARDOP_FAULT_PTT_LOST, "connection lost");
			return false;
		}
		if (moved == 0) {
			if (ardop_mono_ms() > deadline) {
				lose(b, ARDOP_FAULT_PTT_LOST,
				     "the radio stopped reading");
				return false;
			}
			ardop_sleep_ms(1);
		}
	}
	return true;
}

/* @p frame has ARDOP_WS_HEADER_MAX spare bytes before its payload, so that a
 * frame goes out in one send. */
static bool send_frame(ardop_tci_backend *b, ardop_ws_opcode op,
		       uint8_t *frame, size_t len)
{
	uint8_t head[ARDOP_WS_HEADER_MAX];
	b->mask = b->mask * 1664525u + 1013904223u;
	size_t h = ardop_ws_seal(op, b->mask, head,
				 frame + ARDOP_WS_HEADER_MAX, len);
	uint8_t *start = frame + ARDOP_WS_HEADER_MAX - h;
	memcpy(start, head, h);
	return send_all(b, start, h + len);
}

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
static bool send_text(ardop_tci_backend *b, const char *fmt, ...)
{
	char text[128];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(text, sizeof text, fmt, ap);
	va_end(ap);
	if (n < 0 || (size_t)n >= sizeof text)
		return false;

	uint8_t frame[ARDOP_WS_HEADER_MAX + sizeof text];
	memcpy(frame + ARDOP_WS_HEADER_MAX, text, (size_t)n);
	return send_frame(b, ARDOP_WS_TEXT, frame, (size_t)n);
}

/* Answer the transmit requests that can be answered now. */
static void serve_pending(ardop_tci_backend *b)
{
	size_t done = 0;
	if (ardop_ring_avail(&b->tx) >= TX_PRIME || b->flushing)
		b->primed = true;
	if (!b->primed)
		return;
	while (b->fault == ARDOP_FAULT_NONE && done < b->npending) {
		ardop_tci_header h = b->pending[done];
		size_t want = h.length / h.channels;
		if (!b->flushing && ardop_ring_avail(&b->tx) < want)
			break;

		int16_t pcm[TX_VALUES_MAX];
		size_t got = ardop_ring_read(&b->tx, pcm, want);
		memset(pcm + got, 0, (want - got) * sizeof pcm[0]);

		uint8_t frame[ARDOP_WS_HEADER_MAX + ARDOP_TCI_HEADER_LEN
			      + TX_VALUES_MAX * 4];
		uint8_t *body = frame + ARDOP_WS_HEADER_MAX;
		h.type = ARDOP_TCI_TX_AUDIO;
		h.format = ARDOP_TCI_FLOAT32;
		ardop_tci_header_put(body, &h);
		ardop_tci_tx_samples(pcm, want, h.channels,
				     body + ARDOP_TCI_HEADER_LEN);
		if (!send_frame(b, ARDOP_WS_BINARY, frame,
				ARDOP_TCI_HEADER_LEN + h.length * 4u))
			return;

		if (got > 0) {
			double now = (double)ardop_mono_ms();
			if (b->playout_end < now)
				b->playout_end = now;
			b->playout_end += (double)got * 1000.0 / RATE;
		}
		done++;
	}
	b->npending -= done;
	memmove(b->pending, b->pending + done,
		b->npending * sizeof b->pending[0]);
}

/* --- receiving ------------------------------------------------------------- */

static void on_text(ardop_tci_backend *b, char *text)
{
	ardop_tci_cmd c;
	while (ardop_tci_next_cmd(&text, &c)) {
		if (!strcmp(c.name, "ready")) {
			b->ready = true;
		} else if (!strcmp(c.name, "vfo") && c.nargs == 3
			   && !strcmp(c.arg[0], "0")
			   && !strcmp(c.arg[1], "0")) {
			b->freq = strtoull(c.arg[2], NULL, 10);
		} else if (!strcmp(c.name, "device") && c.nargs >= 1) {
			fprintf(stderr, "tci: radio is %s\n", c.arg[0]);
		} else if (!strcmp(c.name, "modulation") && c.nargs == 2
			   && !strcmp(c.arg[0], "0")) {
			const char *m = c.arg[1];
			if (strcmp(m, "DIGU") && strcmp(m, "digu")
			    && strcmp(m, "USB") && strcmp(m, "usb"))
				fprintf(stderr, "tci: the radio is in %s; ARDOP "
					"needs DIGU or USB\n", m);
		}
	}
}

static void on_binary(ardop_tci_backend *b, const uint8_t *p, size_t len)
{
	ardop_tci_header h;
	if (!ardop_tci_header_get(p, len, &h))
		return;

	if (h.type == ARDOP_TCI_RX_AUDIO && h.receiver == 0) {
		if (h.sample_rate != RATE || h.format != ARDOP_TCI_FLOAT32) {
			lose(b, ARDOP_FAULT_CAPTURE_LOST,
			     "the radio will not send 12 kHz float audio");
			return;
		}
		b->last_rx_ms = ardop_mono_ms();
		b->rx_started = true;
		/* While transmitting this is our own signal, or silence. */
		if (b->keyed)
			return;
		int16_t pcm[TX_VALUES_MAX];
		size_t n = ardop_tci_rx_samples(&h, p + ARDOP_TCI_HEADER_LEN,
						len - ARDOP_TCI_HEADER_LEN,
						pcm, TX_VALUES_MAX);
		(void)ardop_ring_write(&b->rx, pcm, n);
	} else if (h.type == ARDOP_TCI_TX_CHRONO && b->keyed && !b->no_audio) {
		if (h.sample_rate != RATE || h.length == 0
		    || h.length > TX_VALUES_MAX || h.length % h.channels
		    || h.length / h.channels > TX_RING) {
			lose(b, ARDOP_FAULT_PLAYBACK_LOST,
			     "the radio asked for transmit audio in a form "
			     "this modem cannot supply");
			return;
		}
		if (b->npending < MAX_PENDING)
			b->pending[b->npending++] = h;
	}
}

static void on_frame(ardop_tci_backend *b, const ardop_ws_frame *f, uint8_t *p)
{
	if (!f->fin || f->opcode == ARDOP_WS_CONT) {
		lose(b, ARDOP_FAULT_CAPTURE_LOST,
		     "the radio sent a split message, which is not supported");
		return;
	}
	switch (f->opcode) {
	case ARDOP_WS_TEXT: {
		/* Borrow the byte after the payload for a terminator. */
		uint8_t saved = p[f->payload_len];
		p[f->payload_len] = 0;
		on_text(b, (char *)p);
		p[f->payload_len] = saved;
		break;
	}
	case ARDOP_WS_BINARY:
		on_binary(b, p, f->payload_len);
		break;
	case ARDOP_WS_PING: {
		uint8_t pong[ARDOP_WS_HEADER_MAX + 125];
		size_t n = f->payload_len > 125 ? 125 : f->payload_len;
		memcpy(pong + ARDOP_WS_HEADER_MAX, p, n);
		(void)send_frame(b, ARDOP_WS_PONG, pong, n);
		break;
	}
	case ARDOP_WS_CLOSE:
		lose(b, ARDOP_FAULT_CAPTURE_LOST,
		     "the radio closed the connection");
		break;
	case ARDOP_WS_CONT:
	case ARDOP_WS_PONG:
	default:
		break;
	}
}

static void consume(ardop_tci_backend *b, size_t n)
{
	b->in_len -= n;
	memmove(b->in, b->in + n, b->in_len);
}

/* Read what has arrived. The last byte of `in` is never filled, so on_frame can
 * always terminate a text payload. @return bytes read. */
static size_t fill(ardop_tci_backend *b)
{
	size_t moved = 0;
	ardop_net_status s = ardop_net_recv(b->sock, b->in + b->in_len,
					    sizeof b->in - 1 - b->in_len,
					    &moved);
	if (s == ARDOP_NET_CLOSED || s == ARDOP_NET_ERROR)
		lose(b, ARDOP_FAULT_CAPTURE_LOST, "connection lost");
	b->in_len += moved;
	return moved;
}

/* Wait up to @p timeout_ms for the server, then handle all it has sent. */
static void pump(ardop_tci_backend *b, int timeout_ms)
{
	bool ready = false;
	if (b->fault != ARDOP_FAULT_NONE)
		return;
	(void)ardop_net_wait(&b->sock, 1, timeout_ms, &ready);

	while (b->fault == ARDOP_FAULT_NONE) {
		size_t used = 0;
		ardop_ws_frame f;
		ardop_ws_result r;
		while ((r = ardop_ws_parse(b->in + used, b->in_len - used,
					   WS_MAX, &f)) == ARDOP_WS_FRAME_OK) {
			on_frame(b, &f, b->in + used + f.header_len);
			used += f.header_len + f.payload_len;
			if (b->fault != ARDOP_FAULT_NONE)
				return;
		}
		if (r == ARDOP_WS_FRAME_BAD) {
			lose(b, ARDOP_FAULT_CAPTURE_LOST,
			     "the radio sent something that is not TCI");
			return;
		}
		if (used)
			consume(b, used);
		if (fill(b) == 0)
			break;
	}
	if (b->keyed && !b->no_audio)
		serve_pending(b);
}

/* --- platform ops ---------------------------------------------------------- */

static size_t tci_read_audio(void *ctx, int16_t *buf, size_t max)
{
	ardop_tci_backend *b = ctx;
	if (b->fault != ARDOP_FAULT_NONE)
		return 0;

	/* 0 returns are allowed, and returning lets the host port be served
	 * while the radio is quiet. */
	pump(b, ardop_ring_avail(&b->rx) ? 0 : 100);
	size_t n = ardop_ring_read(&b->rx, buf, max);
	if (n > 0)
		return n;

	uint64_t now = ardop_mono_ms();
	if (b->rx_started) {
		if (now - b->last_rx_ms > RX_LOST_MS)
			lose(b, ARDOP_FAULT_CAPTURE_LOST,
			     "receive audio stopped");
	} else if (!b->warned_no_rx && now - b->opened_ms > RX_LOST_MS) {
		/* Not a fault: starting the modem before switching the radio
		 * on is an ordinary thing to do. */
		b->warned_no_rx = true;
		fprintf(stderr, "tci: connected, but no receive audio yet. Is "
			"the radio switched on in Thetis?\n");
	}
	return 0;
}

static void tci_write_audio(void *ctx, const int16_t *buf, size_t n)
{
	ardop_tci_backend *b = ctx;
	uint64_t deadline = ardop_mono_ms() + TX_STALL_MS;
	while (b->fault == ARDOP_FAULT_NONE) {
		size_t k = ardop_ring_write(&b->tx, buf, n);
		buf += k;
		n -= k;
		if (k > 0)
			deadline = ardop_mono_ms() + TX_STALL_MS;
		pump(b, n > 0 ? 20 : 0);
		if (n == 0)
			return;
		if (ardop_mono_ms() > deadline)
			lose(b, ARDOP_FAULT_PLAYBACK_LOST,
			     "the radio keyed but is not asking for transmit "
			     "audio");
	}
}

static void drain_tx(ardop_tci_backend *b)
{
	uint64_t deadline = ardop_mono_ms() + TX_STALL_MS;
	b->flushing = true;
	serve_pending(b);
	while (b->fault == ARDOP_FAULT_NONE && ardop_ring_avail(&b->tx) > 0) {
		pump(b, 20);
		if (ardop_mono_ms() > deadline)
			lose(b, ARDOP_FAULT_PLAYBACK_LOST,
			     "the radio stopped asking for transmit audio");
	}

	double until = b->playout_end + b->tail_ms;
	while (b->fault == ARDOP_FAULT_NONE) {
		double now = (double)ardop_mono_ms();
		if (now >= until)
			break;
		pump(b, (int)(until - now) + 1);
	}
	b->flushing = false;
}

static void tci_set_ptt(void *ctx, bool key)
{
	ardop_tci_backend *b = ctx;
	if (key == b->keyed)
		return;

	b->npending = 0;
	if (key) {
		ardop_ring_reset(&b->tx);
		b->playout_end = 0.0;
		b->primed = false;
		b->keyed = send_text(b, "trx:0,true,tci;");
		return;
	}

	drain_tx(b);
	/* Even after a fault: a radio that merely stopped asking for audio is
	 * still keyed, and must be told to stop. */
	(void)send_text(b, "trx:0,false,tci;");
	/* Whatever is already in the socket was captured during the over. */
	pump(b, 0);
	b->keyed = false;
	b->npending = 0;
	ardop_ring_reset(&b->tx);
	ardop_ring_reset(&b->rx);
	b->last_rx_ms = ardop_mono_ms();
}

static uint64_t tci_wall_ms(void *ctx)
{
	(void)ctx;
	return ardop_wall_ms();
}

/* --- open / close ---------------------------------------------------------- */

static bool split_address(const char *spec, char *host, size_t cap,
			  uint16_t *port)
{
	const char *colon = strrchr(spec, ':');
	size_t n = colon ? (size_t)(colon - spec) : strlen(spec);
	if (n == 0 || n >= cap)
		return false;
	memcpy(host, spec, n);
	host[n] = '\0';
	*port = ARDOP_TCI_DEFAULT_PORT;
	if (colon) {
		char *end = NULL;
		unsigned long v = strtoul(colon + 1, &end, 10);
		if (end == colon + 1 || *end || v == 0 || v > 65535)
			return false;
		*port = (uint16_t)v;
	}
	return true;
}

static bool upgrade(ardop_tci_backend *b, const char *host, uint16_t port)
{
	char req[512];
	/* The key only exists to defeat caching proxies; it is not a secret, so
	 * the one from RFC 6455 serves. */
	int n = snprintf(req, sizeof req,
			 "GET / HTTP/1.1\r\nHost: %s:%u\r\n"
			 "Upgrade: websocket\r\nConnection: Upgrade\r\n"
			 "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
			 "Sec-WebSocket-Version: 13\r\n\r\n",
			 host, (unsigned)port);
	if (n < 0 || (size_t)n >= sizeof req
	    || !send_all(b, (const uint8_t *)req, (size_t)n))
		return false;

	uint64_t deadline = ardop_mono_ms() + OPEN_TIMEOUT_MS;
	while (b->fault == ARDOP_FAULT_NONE && ardop_mono_ms() < deadline) {
		bool ready = false;
		(void)ardop_net_wait(&b->sock, 1, 100, &ready);
		if (ready)
			(void)fill(b);
		b->in[b->in_len] = 0;
		char *head = (char *)b->in;
		char *end = strstr(head, "\r\n\r\n");
		if (!end)
			continue;
		if (strncmp(head, "HTTP/1.1 101", 12) != 0)
			break;
		consume(b, (size_t)(end - head) + 4);
		return true;
	}
	fprintf(stderr, "tci: %s:%u is not a TCI server\n", host,
		(unsigned)port);
	return false;
}

ardop_tci_backend *ardop_backend_tci_open(const ardop_tci_config *cfg,
					  ardop_platform_ops *ops)
{
	const char *spec = cfg->address ? cfg->address : "127.0.0.1";
	char host[256];
	uint16_t port;
	if (!split_address(spec, host, sizeof host, &port)) {
		fprintf(stderr, "tci: '%s' is not HOST:PORT\n", spec);
		return NULL;
	}

	ardop_tci_backend *b = calloc(1, sizeof *b);
	if (!b)
		return NULL;
	b->tail_ms = cfg->tail_ms;
	b->no_audio = cfg->no_audio;
	b->mask = (uint32_t)ardop_wall_ms();
	(void)ardop_ring_init(&b->rx, b->rx_store, RX_RING);
	(void)ardop_ring_init(&b->tx, b->tx_store, TX_RING);

	b->sock = ardop_net_connect(host, port);
	if (!ardop_net_valid(b->sock)) {
		fprintf(stderr, "tci: cannot reach %s:%u. Is the TCI server "
			"switched on in Thetis?\n", host, (unsigned)port);
		free(b);
		return NULL;
	}
	if (!ardop_net_set_nonblock(b->sock) || !upgrade(b, host, port))
		goto fail;

	uint64_t deadline = ardop_mono_ms() + OPEN_TIMEOUT_MS;
	while (!b->ready && b->fault == ARDOP_FAULT_NONE) {
		if (ardop_mono_ms() > deadline) {
			fprintf(stderr, "tci: the radio never said it was "
				"ready\n");
			goto fail;
		}
		pump(b, 100);
	}

	if (!b->no_audio) {
		(void)send_text(b, "audio_samplerate:%u;", (unsigned)RATE);
		(void)send_text(b, "audio_stream_sample_type:float32;");
		(void)send_text(b, "audio_stream_channels:1;");
		(void)send_text(b, "audio_stream_samples:%u;", PACKET);
		(void)send_text(b, "tx_stream_audio_buffering:%u;",
				TX_BUFFER_MS);
		(void)send_text(b, "audio_start:0;");
	}
	/* Asked for outright, because sending it on connect is an option in
	 * Thetis that may be off. */
	(void)send_text(b, "vfo:0,0;");
	if (b->fault != ARDOP_FAULT_NONE)
		goto fail;
	b->opened_ms = ardop_mono_ms();

	memset(ops, 0, sizeof *ops);
	ops->ctx = b;
	ops->read_audio = tci_read_audio;
	ops->write_audio = tci_write_audio;
	ops->set_ptt = tci_set_ptt;
	ops->wall_ms = tci_wall_ms;
	fprintf(stderr, "backend: tci %s:%u\n", host, (unsigned)port);
	return b;

fail:
	ardop_net_close(&b->sock);
	free(b);
	return NULL;
}

void ardop_backend_tci_close(ardop_tci_backend *b)
{
	if (!b)
		return;
	if (b->no_audio)
		ardop_backend_tci_key(b, false);
	else if (b->keyed)
		tci_set_ptt(b, false);
	if (b->fault == ARDOP_FAULT_NONE) {
		uint8_t bye[ARDOP_WS_HEADER_MAX];
		if (!b->no_audio)
			(void)send_text(b, "audio_stop:0;");
		(void)send_frame(b, ARDOP_WS_CLOSE, bye, 0);
	}
	ardop_net_close(&b->sock);
	free(b);
}

ardop_fault ardop_backend_tci_fault(const ardop_tci_backend *b)
{
	return b->fault;
}

size_t ardop_backend_tci_block(const ardop_tci_backend *b)
{
	(void)b;
	return BLOCK;
}

uint64_t ardop_backend_tci_freq(const ardop_tci_backend *b)
{
	return b->freq;
}

bool ardop_backend_tci_set_freq(ardop_tci_backend *b, uint64_t hz)
{
	if (b->keyed || !send_text(b, "vfo:0,0,%" PRIu64 ";", hz))
		return false;
	b->freq = hz;
	return true;
}

void ardop_backend_tci_poll(ardop_tci_backend *b, int wait_ms)
{
	pump(b, wait_ms);
}

void ardop_backend_tci_key(ardop_tci_backend *b, bool key)
{
	if (key == b->keyed)
		return;
	/* Without the third argument the radio transmits its usual audio
	 * source, not audio sent over TCI. */
	bool sent = send_text(b, "trx:0,%s;", key ? "true" : "false");
	b->keyed = key && sent;
}

bool ardop_backend_tci_keyed(const ardop_tci_backend *b)
{
	return b->keyed;
}
