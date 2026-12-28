/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#ifndef ARDOP_SHELL_BACKEND_TCI_H_
#define ARDOP_SHELL_BACKEND_TCI_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "shell/fault.h"
#include "shell/platform.h"

/**
 * @file backend_tci.h
 * @brief A radio reached over TCI: Thetis, or anything else that speaks it.
 *
 * Receive audio, transmit audio, keying and the VFO all travel over one
 * WebSocket, so there is no sound card, no virtual audio cable and no separate
 * ::ardop_ptt. Everything uses receiver 0, which is RX1 / VFO A in Thetis.
 *
 * Everything runs on the modem thread. The socket is only serviced from inside
 * the ::ardop_platform_ops calls, which the driver loop makes continuously;
 * while the modem is busy decoding, the kernel's socket buffer holds the audio.
 */

typedef struct ardop_tci_backend ardop_tci_backend;

#define ARDOP_TCI_DEFAULT_PORT 50001
/** @brief Default for ardop_tci_config::tail_ms. */
#define ARDOP_TCI_DEFAULT_TAIL_MS 80

typedef struct {
	const char *address;  /**< `HOST[:PORT]`; NULL for 127.0.0.1:50001. */
	/**
	 * @brief How long to stay keyed after the radio has taken the last
	 *        sample, to cover its own transmit filters.
	 *
	 * Too short clips the end of every transmission; too long misses the
	 * start of the reply.
	 */
	unsigned tail_ms;
	/**
	 * @brief Only tune and key. Another program has the radio's audio, so
	 *        the radio transmits its usual source (in Thetis, VAC).
	 */
	bool no_audio;
} ardop_tci_config;

/**
 * @brief Connect, negotiate 12 kHz mono audio and fill in @p ops.
 * @return NULL on failure, with a diagnostic already printed.
 */
ardop_tci_backend *ardop_backend_tci_open(const ardop_tci_config *cfg,
					  ardop_platform_ops *ops);

/** @brief Unkey, stop the audio stream and disconnect. */
void ardop_backend_tci_close(ardop_tci_backend *b);

/** @brief The latched fault, or ::ARDOP_FAULT_NONE. */
ardop_fault ardop_backend_tci_fault(const ardop_tci_backend *b);

/** @brief Samples the driver loop should move per iteration. */
size_t ardop_backend_tci_block(const ardop_tci_backend *b);

/** @brief The VFO A dial frequency in Hz, or 0 if the radio has not said. */
uint64_t ardop_backend_tci_freq(const ardop_tci_backend *b);

/** @brief Tune VFO A. Refused while transmitting. */
bool ardop_backend_tci_set_freq(ardop_tci_backend *b, uint64_t hz);

/**
 * @brief With ardop_tci_config::no_audio: handle what the radio has sent,
 *        waiting up to @p wait_ms for it.
 */
void ardop_backend_tci_poll(ardop_tci_backend *b, int wait_ms);

/** @brief With ardop_tci_config::no_audio: key or unkey, at once. */
void ardop_backend_tci_key(ardop_tci_backend *b, bool key);

/** @brief True between keying and unkeying. */
bool ardop_backend_tci_keyed(const ardop_tci_backend *b);

#endif /* ARDOP_SHELL_BACKEND_TCI_H_ */
