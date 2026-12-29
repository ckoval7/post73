/* SPDX-License-Identifier: MIT */
/*
 * resample_decode_wav -- decode a WAV as a sound card at another rate would
 * deliver it.
 *
 *     resample_decode_wav [-r RATE] [-alias] file.wav
 *
 * Interpolates the 12 kHz recording up to RATE, brings it back down as the sound
 * card backend does, and decodes it. The output is that of shell_decode_wav.
 *
 * -alias adds a strong tone at RATE that dropping samples without a filter would
 * fold to 1500 Hz, the middle of the passband. The same tone put at 1500 Hz to
 * begin with, where no filter can remove it, spoils most of the recordings.
 *
 * The interpolator is our own, so this doesn't show that a real card's audio
 * decodes.
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shell/resample.h"

#include "golden_shell.h"

/*
 * An interferer outside the modem's band that naive
 * decimation folds to 1500 Hz -- the middle of the
 * passband: 10500 aliases to |10500 - 12000|.
 */
static void add_alias(int16_t *high, size_t n, unsigned rate)
{
	double fs = rate;
	double f = 12000.0 - 1500.0;
	double amp = 32767.0 * 0.316;   /* -10 dBFS */
	for (size_t i = 0; i < n; i++) {
		double v = high[i] + amp * sin(2.0 * 3.14159265358979 * f
					       * (double)i / fs);
		if (v > 32767.0)
			v = 32767.0;
		if (v < -32768.0)
			v = -32768.0;
		high[i] = (int16_t)v;
	}
}

/* Takes the samples up to the card's rate and back down, in place. */
static bool through_card(ardop_resampler *up, ardop_resampler *down,
			 unsigned rate, bool alias, int16_t *samples, size_t n)
{
	size_t nhigh = ardop_resample_out_for(up, n);
	int16_t *high = calloc(nhigh, sizeof *high);
	int16_t *back = calloc(ardop_resample_out_for(down, nhigh), sizeof *back);
	if (!high || !back) {
		fprintf(stderr, "out of memory\n");
		free(high);
		free(back);
		return false;
	}

	/* Up: what a card at that rate delivers, band-limited. */
	(void)ardop_resample(up, samples, n, high);
	if (alias)
		add_alias(high, nhigh, rate);

	/* Down: what the backend does with it. */
	size_t nback = ardop_resample(down, high, nhigh, back);
	if (nback > n)
		nback = n;
	memcpy(samples, back, nback * sizeof *samples);
	memset(samples + nback, 0, (n - nback) * sizeof *samples);
	free(high);
	free(back);
	return true;
}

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

	if (rate != 12000
	    && !through_card(&up, &down, rate, alias, samples, (size_t)nsamp)) {
		free(samples);
		return 2;
	}

	bool ok = decode_samples(samples, nsamp);
	free(samples);
	return ok ? 0 : 2;
}
