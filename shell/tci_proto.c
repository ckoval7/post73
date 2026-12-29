/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "shell/tci_proto.h"

#include <string.h>

/**
 * @file tci_proto.c
 * @brief TCI wire format (see tci_proto.h).
 */

ardop_ws_result ardop_ws_parse(const uint8_t *buf, size_t len, size_t max,
			       ardop_ws_frame *out)
{
	if (len < 2)
		return ARDOP_WS_FRAME_MORE;
	if (buf[1] & 0x80u)
		return ARDOP_WS_FRAME_BAD;

	uint64_t n = buf[1] & 0x7Fu;
	size_t extra = 0;   /* Bytes of a longer length, after these two. */
	if (n == 126)
		extra = 2;
	else if (n == 127)
		extra = 8;
	if (len < 2 + extra)
		return ARDOP_WS_FRAME_MORE;
	if (extra) {
		n = 0;
		for (size_t i = 0; i < extra; i++)
			n = (n << 8) | buf[2 + i];
	}
	if (n > max)
		return ARDOP_WS_FRAME_BAD;

	out->opcode = (ardop_ws_opcode)(buf[0] & 0x0Fu);
	out->fin = (buf[0] & 0x80u) != 0;
	out->header_len = 2 + extra;
	out->payload_len = (size_t)n;
	return (len - out->header_len < out->payload_len)
		? ARDOP_WS_FRAME_MORE : ARDOP_WS_FRAME_OK;
}

size_t ardop_ws_seal(ardop_ws_opcode op, uint32_t mask, uint8_t *header,
		     uint8_t *payload, size_t len)
{
	size_t n = 0;
	header[n++] = (uint8_t)(0x80u | (unsigned)op);
	if (len < 126) {
		header[n++] = (uint8_t)(0x80u | len);
	} else if (len <= 0xFFFFu) {
		header[n++] = 0x80u | 126u;
		header[n++] = (uint8_t)(len >> 8);
		header[n++] = (uint8_t)(len & 0xFFu);
	} else {
		header[n++] = 0x80u | 127u;
		for (int s = 56; s >= 0; s -= 8)
			header[n++] = (uint8_t)(((uint64_t)len >> s) & 0xFFu);
	}

	uint8_t key[4];
	for (unsigned i = 0; i < 4; i++) {
		key[i] = (uint8_t)((mask >> (8 * i)) & 0xFFu);
		header[n++] = key[i];
	}
	for (size_t i = 0; i < len; i++)
		payload[i] = (uint8_t)(payload[i] ^ key[i & 3u]);
	return n;
}

static uint32_t get_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
		| ((uint32_t)p[3] << 24);
}

static void put_le32(uint8_t *p, uint32_t v)
{
	for (unsigned i = 0; i < 4; i++)
		p[i] = (uint8_t)((v >> (8 * i)) & 0xFFu);
}

bool ardop_tci_header_get(const uint8_t *p, size_t len, ardop_tci_header *out)
{
	if (len < ARDOP_TCI_HEADER_LEN)
		return false;
	out->receiver = get_le32(p);
	out->sample_rate = get_le32(p + 4);
	out->format = get_le32(p + 8);
	/* 12 is a codec and 16 a checksum; both are unused and zero. */
	out->length = get_le32(p + 20);
	out->type = get_le32(p + 24);
	out->channels = get_le32(p + 28);
	if (out->channels == 0)
		out->channels = 2;
	return out->channels <= 2;
}

void ardop_tci_header_put(uint8_t *p, const ardop_tci_header *h)
{
	memset(p, 0, ARDOP_TCI_HEADER_LEN);
	put_le32(p, h->receiver);
	put_le32(p + 4, h->sample_rate);
	put_le32(p + 8, h->format);
	put_le32(p + 20, h->length);
	put_le32(p + 24, h->type);
	put_le32(p + 28, h->channels);
}

size_t ardop_tci_rx_samples(const ardop_tci_header *h, const uint8_t *payload,
			    size_t payload_len, int16_t *out, size_t max)
{
	size_t values = payload_len / 4;
	if (values > h->length)
		values = h->length;
	size_t n = values / h->channels;
	if (n > max)
		n = max;

	for (size_t i = 0; i < n; i++) {
		uint32_t bits = get_le32(payload + 4 * i * h->channels);
		float f;
		memcpy(&f, &bits, sizeof f);
		f *= 32768.0f;
		if (f >= 32767.0f)
			out[i] = 32767;
		else if (f <= -32768.0f)
			out[i] = -32768;
		else if (f == f)
			out[i] = (int16_t)(f < 0.0f ? f - 0.5f : f + 0.5f);
		else
			out[i] = 0;
	}
	return n;
}

void ardop_tci_tx_samples(const int16_t *in, size_t n, uint32_t channels,
			  uint8_t *payload)
{
	for (size_t i = 0; i < n; i++) {
		float f = (float)in[i] / 32768.0f;
		uint32_t bits;
		memcpy(&bits, &f, sizeof bits);
		for (uint32_t c = 0; c < channels; c++, payload += 4)
			put_le32(payload, bits);
	}
}

static char *trim(char *s)
{
	while (*s == ' ' || *s == '\r' || *s == '\n' || *s == '\t')
		s++;
	size_t n = strlen(s);
	while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\r'
			 || s[n - 1] == '\n' || s[n - 1] == '\t'))
		s[--n] = '\0';
	return s;
}

bool ardop_tci_next_cmd(char **cursor, ardop_tci_cmd *out)
{
	while (**cursor) {
		char *s = *cursor;
		char *end = strchr(s, ';');
		if (end) {
			*end = '\0';
			*cursor = end + 1;
		} else {
			*cursor = s + strlen(s);
		}

		char *args = strchr(s, ':');
		if (args)
			*args++ = '\0';
		s = trim(s);
		if (!*s)
			continue;
		for (char *c = s; *c; c++)
			if (*c >= 'A' && *c <= 'Z')
				*c = (char)(*c - 'A' + 'a');

		memset(out, 0, sizeof *out);
		out->name = s;
		while (args && out->nargs < ARDOP_TCI_MAX_ARGS) {
			char *comma = strchr(args, ',');
			if (comma)
				*comma = '\0';
			out->arg[out->nargs++] = trim(args);
			args = comma ? comma + 1 : NULL;
		}
		return true;
	}
	return false;
}
