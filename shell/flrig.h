/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#ifndef ARDOP_SHELL_FLRIG_H_
#define ARDOP_SHELL_FLRIG_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @file flrig.h
 * @brief Keying and tuning a radio through a running flrig.
 *
 * flrig supports far more radios than ptt_cat.h ever will. It listens for
 * XML-RPC over HTTP, by default on port 12345: one small POST per command, on a
 * connection it keeps open.
 *
 * Every call here waits for flrig's answer, and flrig waits for the radio.
 */

typedef struct ardop_flrig ardop_flrig;

/** @brief Port flrig listens on unless told otherwise. */
#define ARDOP_FLRIG_PORT 12345

/**
 * @brief Connect, and check that flrig has a radio on line.
 * @return NULL on failure, with a diagnostic already printed.
 */
ardop_flrig *ardop_flrig_open(const char *host, uint16_t port);

/** @brief The radio's name as flrig gives it. */
const char *ardop_flrig_radio(const ardop_flrig *f);

/**
 * @brief Key or unkey.
 * @return false if flrig is gone or has lost its radio. flrig does not say
 *         whether the radio obeyed.
 */
bool ardop_flrig_set_ptt(ardop_flrig *f, bool key);

/** @brief Frequency of the VFO in use, in Hz; 0 if unknown. */
uint64_t ardop_flrig_get_freq(ardop_flrig *f);

/** @brief Tune the VFO in use, and select the radio's USB data mode if it has
 *         one flrig names. */
bool ardop_flrig_set_freq(ardop_flrig *f, uint64_t hz);

void ardop_flrig_close(ardop_flrig *f);

/* --- pure helpers, exposed for tests --- */

/**
 * @brief Build a request.
 * @param type  XML-RPC type of the one argument ("i4", "double", "string"), or
 *              NULL for none.
 * @return Its length, or 0 if it does not fit.
 */
size_t ardop_flrig_request(const char *method, const char *type,
			   const char *arg, char *out, size_t cap);

/** @brief What a response read so far amounts to. */
typedef enum {
	ARDOP_FLRIG_INCOMPLETE = 0,
	ARDOP_FLRIG_OK,
	ARDOP_FLRIG_BAD,      /**< Not a success: an HTTP error or an XML fault. */
} ardop_flrig_status;

/**
 * @brief Examine a NUL-terminated response of @p n bytes.
 * @param body Receives the start of the XML when the result is
 *             ::ARDOP_FLRIG_OK.
 */
ardop_flrig_status ardop_flrig_response(const char *buf, size_t n,
					const char **body);

/**
 * @brief Copy out the next value's text, without its type tag.
 * @param xml Advanced past the value, so a list can be walked.
 * @return false when there are no more.
 */
bool ardop_flrig_next_value(const char **xml, char *out, size_t cap);

#endif /* ARDOP_SHELL_FLRIG_H_ */
