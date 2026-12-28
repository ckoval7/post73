/* SPDX-License-Identifier: MIT */
/*
 * shell_decode_wav -- decode a WAV through the whole receiver.
 *
 * Feeds the WAV to `ardop_runtime_rx`, as the running program does with captured
 * audio, in receive-only mode, and prints a line for every decoded frame:
 *
 *     <frame_type_name>\t<quality>\t<payload_hex>
 *
 * test_golden_core.py compares that with the manifest. See README.md.
 */

#include <stdio.h>
#include <stdlib.h>

#include "golden_shell.h"

int main(int argc, char **argv)
{
	if (argc != 2) {
		fprintf(stderr, "usage: %s file.wav\n", argv[0]);
		return 2;
	}

	long nsamp = 0;
	int16_t *samples = load_samples(argv[1], &nsamp);
	if (!samples)
		return 2;

	bool ok = decode_samples(samples, nsamp);
	free(samples);
	return ok ? 0 : 2;
}
