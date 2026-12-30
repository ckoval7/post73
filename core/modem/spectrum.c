/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "modem/spectrum.h"

#include <math.h>
#include <stdbool.h>

#include "modem/fft.h"

void ardop_spectrum_window(float *w)
{
	const double step = 2.0 * 3.14159265358979323846 / ARDOP_SPECTRUM_WINDOW;
	for (int i = 0; i < ARDOP_SPECTRUM_WINDOW; i++)
		w[i] = (float)(0.35875 - 0.48829 * cos(step * i)
			       + 0.14128 * cos(2 * step * i)
			       - 0.01168 * cos(3 * step * i));
}

void ardop_spectrum(const float *window, const int16_t *samples, float *mag_out)
{
	float windowed[ARDOP_SPECTRUM_WINDOW];
	float re[ARDOP_SPECTRUM_WINDOW];
	float im[ARDOP_SPECTRUM_WINDOW];

	for (int i = 0; i < ARDOP_SPECTRUM_WINDOW; i++)
		windowed[i] = (float)samples[i] * window[i];
	ardop_fft(ARDOP_SPECTRUM_WINDOW, windowed, re, im, false);

	for (int i = 0; i < ARDOP_SPECTRUM_BINS; i++) {
		const float r = re[i + ARDOP_SPECTRUM_FIRST_BIN];
		const float m = im[i + ARDOP_SPECTRUM_FIRST_BIN];
		mag_out[i] = r * r + m * m;
	}
}
