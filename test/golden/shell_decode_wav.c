/* SPDX-License-Identifier: MIT */
/*
 * shell_decode_wav -- decode a WAV through the assembled rebuilt *shell*.
 *
 * Where core_decode_wav pushes samples straight through `ardop_demod_push`,
 * this drives the whole shell path the running program uses: it feeds the WAV
 * to `ardop_runtime_rx` (which runs the demod, steps the link in receive-only
 * mode, and emits observations) and reconstructs each decoded frame from the
 * ARDOP_OBS_RX_FRAME / ARDOP_OBS_RX_DATA stream. The output is byte-for-byte
 * the same one-line-per-frame format core_decode_wav prints:
 *
 *     <frame_type_name>\t<quality>\t<payload_hex>
 *
 * so test_golden_core.py judges it against the manifest unchanged (run with
 * GOLDEN_DECODE_BIN=shell_decode_wav). Passing proves the shell wires the
 * demodulator -- runtime, link (RXO), observer -- exactly as the core does, on
 * real recorded ardopcf audio. See test/golden/README.md and analysis/13 W3.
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
