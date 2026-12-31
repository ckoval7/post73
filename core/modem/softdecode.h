/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#ifndef ARDOP_MODEM_SOFTDECODE_H_
#define ARDOP_MODEM_SOFTDECODE_H_

#include <stdbool.h>
#include <stdint.h>

#include "codec/rs.h"

/**
 * @file softdecode.h
 * @brief A second, more patient attempt at a frame the plain decoder gave up on.
 *
 * The inherited decoder turns every symbol into bits first and only then asks
 * Reed-Solomon to repair them, so a symbol that was nearly a coin toss counts
 * the same as one received cleanly. The functions here keep how sure the
 * receiver was of each symbol, and spend the parity on the doubtful ones.
 *
 * Everything is receive-local. Nothing here changes what goes on the air, and
 * the frame's CRC still has the last word on every candidate.
 */

/** Most symbols one carrier's block can hold (4FSK: 253 bytes x 4). */
#define ARDOP_SOFT_MAX_SYMBOLS 1024

/** A complex symbol. */
typedef struct {
	float re;
	float im;
} ardop_cplx;

/**
 * @brief Turn 4FSK tone energies into log-likelihoods.
 *
 * @param[in]  energy  Four tone energies per symbol.
 * @param[in]  nsym    Number of symbols.
 * @param[in,out] llr  Four values per symbol; the new ones are added, so
 *                     repeated copies of a frame combine.
 */
void ardop_soft_fsk(const int32_t *energy, int nsym, float *llr);

/**
 * @brief Turn one carrier's PSK or 16QAM symbols into log-likelihoods.
 *
 * Follows the carrier's phase through the frame using the symbols on both
 * sides, instead of comparing each symbol only with the one before it.
 *
 * @param[in]  z      nsym + 1 symbols; z[0] is the reference symbol.
 * @param[in]  nsym   Number of data symbols.
 * @param[in]  order  Phases in the constellation: 4 or 8.
 * @param[in]  qam    True for 16QAM (8 phases, two amplitudes).
 * @param[in,out] llr Added to: 4, 8 or 16 values per symbol, indexed by the
 *                    symbol's bits as sent.
 */
void ardop_soft_psk(const ardop_cplx *z, int nsym, int order, bool qam,
		    float *llr);

/**
 * @brief Reed-Solomon decode using the log-likelihoods.
 *
 * Tries erasing the least certain bytes, then swapping the least certain
 * symbols for their runners-up, until the frame's CRC accepts a candidate.
 *
 * @param[in]  rs         Reed-Solomon context.
 * @param[in]  llr        (1 << bits) values per symbol.
 * @param[in]  bits       Bits per symbol: 2, 3 or 4.
 * @param[in]  data_len   Data bytes in the block.
 * @param[in]  rs_len     Parity bytes in the block.
 * @param[in]  frame_type Frame type, which the CRC covers.
 * @param[out] raw        The corrected block, data_len + rs_len + 3 bytes.
 *                        Written only on success.
 * @return true if a candidate passed the CRC.
 */
bool ardop_soft_rs_decode(const ardop_rs *rs, const float *llr, int bits,
			  int data_len, int rs_len, uint8_t frame_type,
			  uint8_t *raw);

#endif /* ARDOP_MODEM_SOFTDECODE_H_ */
