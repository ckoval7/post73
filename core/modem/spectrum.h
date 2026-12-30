/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#ifndef ARDOP_MODEM_SPECTRUM_H_
#define ARDOP_MODEM_SPECTRUM_H_

#include <stdint.h>

/**
 * @file spectrum.h
 * @brief The waterfall's spectrum.
 *
 * Twice the resolution of the busy detector's (see busy.h), whose thresholds
 * are tuned to its own window and so stay with it. Rows overlap by half, which
 * keeps them as frequent as that detector's.
 */

/** @brief Samples one row looks at (the FFT size). */
#define ARDOP_SPECTRUM_WINDOW 2048
/** @brief New samples from one row to the next. */
#define ARDOP_SPECTRUM_STEP 1024
#define ARDOP_SPECTRUM_FIRST_BIN 50      /**< First transform bin kept (~293 Hz). */
#define ARDOP_SPECTRUM_BINS 412          /**< Bins kept (~293..2701 Hz). */
#define ARDOP_SPECTRUM_BIN_HZ 5.859375f  /**< Bin width, Hz (12000/2048). */

/** @brief Fill @p w with the ::ARDOP_SPECTRUM_WINDOW Blackman-Harris coefficients. */
void ardop_spectrum_window(float *w);

/**
 * @brief Window and transform one block.
 *
 * @param window   From ardop_spectrum_window().
 * @param samples  ::ARDOP_SPECTRUM_WINDOW captured samples.
 * @param mag_out  Receives ::ARDOP_SPECTRUM_BINS power magnitudes.
 */
void ardop_spectrum(const float *window, const int16_t *samples, float *mag_out);

#endif /* ARDOP_MODEM_SPECTRUM_H_ */
