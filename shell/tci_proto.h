/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#ifndef ARDOP_SHELL_TCI_PROTO_H_
#define ARDOP_SHELL_TCI_PROTO_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @file tci_proto.h
 * @brief The bytes of TCI: WebSocket framing, stream headers and text commands.
 *
 * TCI (Transceiver Control Interface) is how ExpertSDR3 and Thetis offer
 * receive audio, transmit audio, keying and tuning over one WebSocket. This
 * file is the pure half: no sockets, no clock, no allocation, so all of it is
 * unit-tested in `test/core/test_tci.c`. backend_tci.c does the I/O.
 */

/* --- WebSocket framing (RFC 6455) ----------------------------------------- */

typedef enum {
	ARDOP_WS_CONT = 0x0,
	ARDOP_WS_TEXT = 0x1,
	ARDOP_WS_BINARY = 0x2,
	ARDOP_WS_CLOSE = 0x8,
	ARDOP_WS_PING = 0x9,
	ARDOP_WS_PONG = 0xA
} ardop_ws_opcode;

/** @brief The most a client frame header takes: 2 + 8 length + 4 mask. */
#define ARDOP_WS_HEADER_MAX 14u

typedef struct {
	ardop_ws_opcode opcode;
	bool fin;
	size_t header_len;    /**< Bytes before the payload. */
	size_t payload_len;
} ardop_ws_frame;

typedef enum {
	ARDOP_WS_FRAME_OK = 0,  /**< A whole frame is present. */
	ARDOP_WS_FRAME_MORE,    /**< Read more and ask again. */
	ARDOP_WS_FRAME_BAD      /**< Masked by the server, or over @p max. */
} ardop_ws_result;

/** @brief Examine the frame at the start of @p buf. */
ardop_ws_result ardop_ws_parse(const uint8_t *buf, size_t len, size_t max,
			       ardop_ws_frame *out);

/**
 * @brief Write a client header for a @p len byte payload, and mask @p payload
 *        in place. A client must mask; a server must refuse one that does not.
 * @return Header bytes written to @p header (at most ::ARDOP_WS_HEADER_MAX).
 */
size_t ardop_ws_seal(ardop_ws_opcode op, uint32_t mask, uint8_t *header,
		     uint8_t *payload, size_t len);

/* --- binary stream frames -------------------------------------------------- */

#define ARDOP_TCI_HEADER_LEN 64u

typedef enum {
	ARDOP_TCI_IQ = 0,
	ARDOP_TCI_RX_AUDIO = 1,
	ARDOP_TCI_TX_AUDIO = 2,
	ARDOP_TCI_TX_CHRONO = 3,   /**< "Send me this much transmit audio now." */
	ARDOP_TCI_LINEOUT = 4
} ardop_tci_stream;

/** @brief The only sample format this client negotiates. */
#define ARDOP_TCI_FLOAT32 3u

/** @brief The header fields that carry meaning. All little-endian uint32. */
typedef struct {
	uint32_t receiver;
	uint32_t sample_rate;
	uint32_t format;
	uint32_t length;    /**< Values in the payload, counting every channel. */
	uint32_t type;
	uint32_t channels;  /**< 1 or 2; 0 on the wire means an older, stereo server. */
} ardop_tci_header;

/** @brief Decode a header. A channel count of 0 is reported as 2. */
bool ardop_tci_header_get(const uint8_t *p, size_t len, ardop_tci_header *out);

/** @brief Encode @p h into the ::ARDOP_TCI_HEADER_LEN bytes at @p p. */
void ardop_tci_header_put(uint8_t *p, const ardop_tci_header *h);

/**
 * @brief Take the first channel of a float payload as 16-bit samples.
 * Clamps, and turns NaN into silence.
 * @return Samples written, at most @p max.
 */
size_t ardop_tci_rx_samples(const ardop_tci_header *h, const uint8_t *payload,
			    size_t payload_len, int16_t *out, size_t max);

/** @brief Write @p n samples as floats, repeated across @p channels. */
void ardop_tci_tx_samples(const int16_t *in, size_t n, uint32_t channels,
			  uint8_t *payload);

/* --- text commands --------------------------------------------------------- */

#define ARDOP_TCI_MAX_ARGS 8

/** @brief `name:arg,arg;` split in place. Names compare lower-case. */
typedef struct {
	const char *name;
	const char *arg[ARDOP_TCI_MAX_ARGS];
	size_t nargs;
} ardop_tci_cmd;

/**
 * @brief Take the next `;`-terminated command from @p *cursor, modifying it.
 * @return false when nothing is left.
 */
bool ardop_tci_next_cmd(char **cursor, ardop_tci_cmd *out);

#endif /* ARDOP_SHELL_TCI_PROTO_H_ */
