/* SPDX-License-Identifier: MIT */
/*
 * resample_decode_wav -- decode the golden corpus the way a 48 kHz sound card
 * would deliver it.
 *
 * analysis/15's exit criteria ask that "a 48 kHz device decimated to 12 kHz
 * decodes the golden corpus at the same rates as a native 12 kHz device". That
 * was never tested: test/core/test_resample.c has eight good cases and every one
 * of them is a synthetic tone, so the anti-alias filter had never met a
 * modulated ARDOP frame.
 *
 * This interpolates the frozen 12 kHz recording up to -r RATE -- which is what a
 * card running at that rate delivers when it captures that same analogue signal,
 * band-limited -- then decimates it back and decodes. Output is byte-for-byte
 * the format core_decode_wav prints, so test_golden_core.py judges it unchanged
 * via GOLDEN_DECODE_BIN.
 *
 *     resample_decode_wav [-r RATE] [-alias] file.wav
 *
 * With -alias an out-of-band interferer is added at the high rate, at a
 * frequency naive decimation folds to exactly 1500 Hz -- dead centre of the
 * ARDOP passband. A decimator that just drops samples passes the plain
 * run and fails this one; the Kaiser low-pass puts the interferer more than
 * 60 dB down. That is the test that actually exercises the anti-alias claim.
 *
 * That the interferer is *loud enough to matter* was checked rather than
 * assumed: moving the same -10 dBFS tone to 1500 Hz, where no filter can remove
 * it, drops the corpus from 17 passing checks to 4. So the out-of-band version
 * passing is the filter doing its job, not the tone being inaudible.
 *
 * ## What this does not prove
 *
 * The high-rate stream is synthesised by *our own* interpolator, so this shows
 * the decimator recovers what that interpolator produced and rejects a known
 * out-of-band tone. It does not show that a real sound card's 48 kHz stream
 * decodes. That claim belongs to a loopback run over real cables, and it stays
 * manual.
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shell/resample.h"

#include "golden_shell.h"

int main(int argc, char **argv)
{
	unsigned rate = 48000;
	bool alias = false;
	const char *path = NULL;

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-r") == 0 && i + 1 < argc)
			rate = (unsigned)strtoul(argv[++i], NULL, 10);
		else if (strcmp(argv[i], "-alias") == 0)
			alias = true;
		else
			path = argv[i];
	}
	static ardop_resampler up, down;
	if (!path || !ardop_resample_init(&up, ARDOP_RESAMPLE_INTERPOLATE, rate)
	    || !ardop_resample_init(&down, ARDOP_RESAMPLE_DECIMATE, rate)) {
		fprintf(stderr, "usage: %s [-r RATE] [-alias] file.wav\n",
			argv[0]);
		return 2;
	}

	long nsamp = 0;
	int16_t *samples = load_samples(path, &nsamp);
	if (!samples)
		return 2;

	if (rate != 12000) {
		size_t nhigh = ardop_resample_out_for(&up, (size_t)nsamp);
		int16_t *high = calloc(nhigh, sizeof *high);
		int16_t *back = calloc(ardop_resample_out_for(&down, nhigh),
				       sizeof *back);
		if (!high || !back) {
			fprintf(stderr, "out of memory\n");
			free(high); free(back); free(samples);
			return 2;
		}

		/* Up: what a card at that rate delivers, band-limited. */
		(void)ardop_resample(&up, samples, (size_t)nsamp, high);

		if (alias) {
			/*
			 * An interferer outside the modem's band that naive
			 * decimation folds to 1500 Hz -- the middle of the
			 * passband: 10500 aliases to |10500 - 12000|.
			 */
			double fs = rate;
			double f = 12000.0 - 1500.0;
			double amp = 32767.0 * 0.316;   /* -10 dBFS */
			for (size_t i = 0; i < nhigh; i++) {
				double v = high[i] +
					   amp * sin(2.0 * 3.14159265358979 * f
						     * (double)i / fs);
				if (v > 32767.0) v = 32767.0;
				if (v < -32768.0) v = -32768.0;
				high[i] = (int16_t)v;
			}
		}

		/* Down: what the backend does with it. */
		size_t nback = ardop_resample(&down, high, nhigh, back);
		if (nback > (size_t)nsamp)
			nback = (size_t)nsamp;

		memcpy(samples, back, nback * sizeof *samples);
		if ((long)nback < nsamp)
			memset(samples + nback, 0,
			       (size_t)(nsamp - (long)nback) * sizeof *samples);
		free(high);
		free(back);
	}

	bool ok = decode_samples(samples, nsamp);
	free(samples);
	return ok ? 0 : 2;
}
