/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#ifndef ARDOP_MODEM_ACQUIRE_H_
#define ARDOP_MODEM_ACQUIRE_H_

#include <stdbool.h>
#include <stdint.h>

#include "modem/softdecode.h"

/**
 * @file acquire.h
 * @brief Finds the start of a weak frame the plain receiver would miss.
 *
 * The inherited receiver finds a frame in steps: the leader, then the symbol
 * timing, then the sync symbol, then the frame type. Each has to succeed by
 * itself on a fraction of a second of signal. This looks at the last 200 ms of
 * the leader, the sync symbol and the ten frame type symbols all at once, and
 * asks which frame type, timing and tuning error explains them best.
 *
 * It only looks for frames of our own session, because the session id in the
 * second byte is much of what makes a weak match trustworthy.
 */

/** Samples in one 50 baud symbol. */
#define ARDOP_ACQ_SYMBOL 240
/** Samples between the starting points tried: six to a symbol. */
#define ARDOP_ACQ_HOP 40
/** Raw samples kept, a power of two. */
#define ARDOP_ACQ_HISTORY 16384
/** Spectrum rows kept, a power of two. */
#define ARDOP_ACQ_ROWS 256
/** Frequencies in a row: 1325 to 1675 Hz, 12.5 Hz apart. */
#define ARDOP_ACQ_BINS 29

/** @brief A frame start that has been found. */
typedef struct {
	uint64_t start;    /**< Where the frame type field begins. */
	float score;       /**< Strength of the match; the threshold is 32. */
	float margin;      /**< Lead over the best type that means otherwise. */
	float offset_hz;   /**< Tuning error. */
	float sn_db;       /**< S/N in 2500 Hz. */
	uint8_t type;
} ardop_acq_match;

/** @brief What to look for. */
typedef struct {
	const uint8_t *types;  /**< Candidate frame types. */
	int n_types;
	uint8_t session_id;    /**< Key of the second byte. */
	float offset_hz;       /**< Expected tuning error. */
	float range_hz;        /**< Look this far either side of it. */
} ardop_acq_query;

/** @brief Search state. Zero it to start. Sample positions count from there. */
typedef struct {
	int16_t history[ARDOP_ACQ_HISTORY];
	uint64_t total;        /**< Samples received. */
	uint64_t rows_done;    /**< Rows computed; row r starts at r * HOP. */
	uint64_t not_before;   /**< Ignore frame starts before this sample. */
	ardop_cplx row[ARDOP_ACQ_ROWS][ARDOP_ACQ_BINS];
	float row_noise[ARDOP_ACQ_ROWS];
	bool have_best;
	ardop_acq_match best;
} ardop_acquire;

/** @brief Add samples to the history. At most ARDOP_ACQ_HISTORY / 2 a call. */
void ardop_acquire_feed(ardop_acquire *a, const int16_t *samples, int n);

/**
 * @brief Search what has arrived since the last call.
 *
 * Part of the leader can look like a frame type field, a fraction of a second
 * before the real one arrives and matches better. So a match is held back for
 * 140 ms.
 *
 * @return true once a match has stood that long; it is then in @p out, and will
 *         not be reported again.
 */
bool ardop_acquire_search(ardop_acquire *a, const ardop_acq_query *q,
			  ardop_acq_match *out);

/** @brief Forget everything before now: a frame has just been dealt with. */
void ardop_acquire_skip(ardop_acquire *a);

#endif /* ARDOP_MODEM_ACQUIRE_H_ */
