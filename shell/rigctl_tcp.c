/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "shell/rigctl_tcp.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shell/net.h"

/**
 * @file rigctl_tcp.c
 * @brief The rigctld subset (see rigctl_tcp.h).
 */

#define MAX_CLIENTS 4
#define LINE_MAX_LEN 128

/* Hamlib's error numbers, as RPRT reports them. */
#define RPRT_OK "RPRT 0\n"
#define RPRT_EINVAL "RPRT -1\n"
#define RPRT_EIO "RPRT -6\n"
#define RPRT_ENAVAIL "RPRT -11\n"

struct client {
	ardop_socket sock;
	char line[LINE_MAX_LEN];
	size_t len;
	bool overlong;
};

struct ardop_rigctl_tcp {
	ardop_socket listener;
	ardop_rigctl_ops ops;
	struct client client[MAX_CLIENTS];
	struct client *keyer;   /**< Who keyed the radio, while it is keyed. */
};

size_t ardop_rigctl_answer(const ardop_rigctl_ops *ops, const char *line,
			   char *out, size_t cap)
{
	char name[32];
	char arg[64] = "";
	const char *reply = RPRT_ENAVAIL;
	char text[64];

	while (*line == ' ')
		line++;
	size_t n = strcspn(line, " ");
	if (n == 0 || n >= sizeof name) {
		reply = RPRT_EINVAL;
		n = 0;
	}
	memcpy(name, line, n);
	name[n] = '\0';
	line += n;
	while (*line == ' ')
		line++;
	snprintf(arg, sizeof arg, "%.63s", line);

	if (!strcmp(name, "f") || !strcmp(name, "\\get_freq")) {
		uint64_t hz = ops->get_freq(ops->ctx);
		if (hz == 0) {
			reply = RPRT_EIO;
		} else {
			snprintf(text, sizeof text, "%" PRIu64 "\n", hz);
			reply = text;
		}
	} else if (!strcmp(name, "F") || !strcmp(name, "\\set_freq")) {
		/* Hamlib's own clients send a decimal fraction of a hertz. */
		char *end = NULL;
		double hz = strtod(arg, &end);
		if (end == arg || *end || !(hz >= 1.0 && hz < 1e12))
			reply = RPRT_EINVAL;
		else
			reply = ops->set_freq(ops->ctx, (uint64_t)(hz + 0.5))
				? RPRT_OK : RPRT_EIO;
	} else if (!strcmp(name, "t") || !strcmp(name, "\\get_ptt")) {
		reply = ops->get_ptt(ops->ctx) ? "1\n" : "0\n";
	} else if (ops->set_ptt
		   && (!strcmp(name, "T") || !strcmp(name, "\\set_ptt"))) {
		/* 2 and 3 choose the microphone or data input. Which one the
		 * radio transmits is a setting of its own here. */
		if (strlen(arg) != 1 || arg[0] < '0' || arg[0] > '3')
			reply = RPRT_EINVAL;
		else
			reply = ops->set_ptt(ops->ctx, arg[0] != '0')
				? RPRT_OK : RPRT_EIO;
	} else if (!strcmp(name, "v") || !strcmp(name, "\\get_vfo")) {
		reply = "VFOA\n";
	} else if (!strcmp(name, "\\chk_vfo")) {
		reply = "0\n";
	} else if (!strcmp(name, "dump_caps") || !strcmp(name, "\\dump_caps")) {
		reply = "Model name: ardopb\n";
	}

	int w = snprintf(out, cap, "%s", reply);
	if (w < 0)
		return 0;
	return (size_t)w < cap ? (size_t)w : cap - 1;
}

ardop_rigctl_tcp *ardop_rigctl_tcp_open(uint16_t port,
					const ardop_rigctl_ops *ops)
{
	ardop_rigctl_tcp *r = calloc(1, sizeof *r);
	if (!r)
		return NULL;
	r->ops = *ops;
	for (size_t i = 0; i < MAX_CLIENTS; i++)
		r->client[i].sock = ARDOP_SOCKET_INVALID;
	r->listener = ardop_net_listen_local(port);
	if (!ardop_net_valid(r->listener)) {
		free(r);
		return NULL;
	}
	return r;
}

static void drop_client(ardop_rigctl_tcp *r, struct client *c)
{
	ardop_net_close(&c->sock);
	if (r->keyer == c) {
		r->keyer = NULL;
		(void)r->ops.set_ptt(r->ops.ctx, false);
	}
}

static void service_client(ardop_rigctl_tcp *r, struct client *c)
{
	char buf[256];
	size_t got = 0;
	ardop_net_status s = ardop_net_recv(c->sock, buf, sizeof buf, &got);
	if (s == ARDOP_NET_CLOSED || s == ARDOP_NET_ERROR) {
		drop_client(r, c);
		return;
	}
	for (size_t i = 0; i < got; i++) {
		if (buf[i] == '\r')
			continue;
		if (buf[i] != '\n') {
			if (c->len + 1 < sizeof c->line)
				c->line[c->len++] = buf[i];
			else
				c->overlong = true;
			continue;
		}
		c->line[c->overlong ? 0 : c->len] = '\0';
		c->len = 0;
		c->overlong = false;
		if (!strcmp(c->line, "q") || !strcmp(c->line, "\\quit")) {
			drop_client(r, c);
			return;
		}
		char reply[80];
		size_t n = ardop_rigctl_answer(&r->ops, c->line, reply,
					       sizeof reply);
		if (!r->ops.set_ptt || !r->ops.get_ptt(r->ops.ctx))
			r->keyer = NULL;
		else if (c->line[0] == 'T' || !strncmp(c->line, "\\set_ptt", 8))
			r->keyer = c;
		size_t moved = 0;
		/* A few bytes into an empty socket buffer. If they do not fit,
		 * the client is not reading and is better dropped. */
		if (ardop_net_send(c->sock, reply, n, &moved) != ARDOP_NET_OK
		    || moved != n) {
			drop_client(r, c);
			return;
		}
	}
}

void ardop_rigctl_tcp_service(ardop_rigctl_tcp *r)
{
	if (!r)
		return;
	for (size_t i = 0; i < MAX_CLIENTS; i++) {
		struct client *c = &r->client[i];
		if (!ardop_net_valid(c->sock)) {
			c->len = 0;
			c->overlong = false;
			c->sock = ardop_net_accept(r->listener, NULL, 0);
		}
		if (ardop_net_valid(c->sock))
			service_client(r, c);
	}
}

void ardop_rigctl_tcp_close(ardop_rigctl_tcp *r)
{
	if (!r)
		return;
	for (size_t i = 0; i < MAX_CLIENTS; i++)
		ardop_net_close(&r->client[i].sock);
	ardop_net_close(&r->listener);
	free(r);
}
