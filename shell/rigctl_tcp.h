/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#ifndef ARDOP_SHELL_RIGCTL_TCP_H_
#define ARDOP_SHELL_RIGCTL_TCP_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @file rigctl_tcp.h
 * @brief Just enough of Hamlib's rigctld for a host program to tune the radio.
 *
 * Pat changes frequency by talking to rigctld. When the modem already holds the
 * radio's only control connection, as it does over TCI, this lets Pat tune
 * through the modem with no Hamlib installed.
 *
 * It listens on the loopback address only: unlike the host port, there is no
 * reason for another machine to retune this one's radio.
 *
 * Keying is refused unless ardop_rigctl_ops::set_ptt is given. The modem keys
 * the radio itself, at the instant its audio needs it; a second program doing so
 * would only fight it. It is given when another modem has the audio (rig_only.h).
 * The radio is then unkeyed if the client that keyed it goes away.
 */

typedef struct {
	void *ctx;
	uint64_t (*get_freq)(void *ctx);             /**< Hz; 0 if unknown. */
	bool (*set_freq)(void *ctx, uint64_t hz);
	bool (*get_ptt)(void *ctx);
	bool (*set_ptt)(void *ctx, bool key);        /**< May be NULL. */
} ardop_rigctl_ops;

typedef struct ardop_rigctl_tcp ardop_rigctl_tcp;

/** @brief Listen on 127.0.0.1:@p port. @return NULL on failure. */
ardop_rigctl_tcp *ardop_rigctl_tcp_open(uint16_t port,
					const ardop_rigctl_ops *ops);

/** @brief Accept clients and answer what they have asked. Never blocks. */
void ardop_rigctl_tcp_service(ardop_rigctl_tcp *r);

void ardop_rigctl_tcp_close(ardop_rigctl_tcp *r);

/**
 * @brief Answer one command line. Exposed for tests.
 * @param line NUL-terminated, without its newline.
 * @return Length of the reply written to @p out.
 */
size_t ardop_rigctl_answer(const ardop_rigctl_ops *ops, const char *line,
			   char *out, size_t cap);

#endif /* ARDOP_SHELL_RIGCTL_TCP_H_ */
