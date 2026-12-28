/* SPDX-License-Identifier: MIT */
#include "shell/resample.h"

#include <math.h>
#include <string.h>

/**
 * @file resample.c
 * @brief Anti-aliased fixed-ratio rate conversion (see resample.h).
 *
 * ## Why a linear-phase FIR and not something cheaper
 *
 * An elliptic IIR of the same stopband costs a fraction of the multiplies. It
 * also has frequency-dependent group delay, and that is disqualifying here:
 * `core/modem/demodulate.c` tracks symbol timing *per carrier* across up to
 * eight carriers spanning ~2 kHz. A filter that delays 2500 Hz differently from
 * 500 Hz smears symbol timing between carriers of the same frame. It would show
 * up as a quiet loss of 16QAM margin, on wideband modes only, on resampling
 * platforms only -- about the least attributable defect available. A symmetric
 * FIR has exactly constant delay by construction, so the whole class is gone.
 *
 * ## Why the passband is 5.4 kHz and not 3 kHz
 *
 * An ARDOP signal lives between 300 and 2600 Hz, so a much narrower filter would
 * pass every carrier. But `core/modem/busy.c` and the telemetry waterfall both
 * look at the *whole* band, and narrowing the passband would change what the
 * busy detector decides and what the operator sees -- on resampling platforms
 * only. The filter's job is to remove what aliases, not to shape the band.
 *
 * ## Float taps, int16 samples
 *
 * The core's DSP is float already. Q15 taps would add a quantisation noise floor
 * that then has to be argued about. The cost is that the unit tests assert
 * within a tolerance rather than bit-equality, which is acceptable precisely
 * because this is device adaptation and is deliberately *not* on the golden
 * path: `test/golden/shell_tx_wav` links the core and the templates only, so
 * nothing here can move the audio `make golden-tx` checks.
 */

/* Our own, rather than <math.h>'s. Some core/ headers redefine M_PI as a float
 * literal because the inherited waveform depends on that exact value; this file
 * has nothing to do with the waveform and should not inherit the accident. */
static const double kPi = 3.14159265358979323846;

/* Passband edge, Hz. The transition is centred just inside the 6 kHz modem
 * Nyquist. A device slower than the modem gets the same fraction of its own. */
#define ARDOP_RESAMPLE_FC 5400.0
#define ARDOP_RESAMPLE_MODEM_RATE 12000

/* Kaiser beta. ~60 dB stopband, which puts folded energy below the quantisation
 * floor of the 16-bit samples it would otherwise contaminate. */
#define ARDOP_RESAMPLE_BETA 5.65

/* Modified Bessel function of the first kind, order zero. */
static double bessel_i0(double x)
{
	double sum = 1.0, term = 1.0;
	for (int k = 1; k < 64; k++) {
		double d = x / (2.0 * (double)k);
		term *= d * d;
		sum += term;
		if (term < sum * 1e-17)
			break;
	}
	return sum;
}

/* sin(pi*x) / (pi*x), with the removable singularity filled in. */
static double sinc_pi(double x)
{
	if (fabs(x) < 1e-12)
		return 1.0;
	double px = kPi * x;
	return sin(px) / px;
}

/* Saturating float -> int16. Interpolation overshoots the source peaks (Gibbs),
 * and a wrapping conversion would turn an overshoot into a full-scale
 * discontinuity -- splatter, radiated. -Wconversion does not catch that, so the
 * clamp is written out. */
static int16_t sat16(float v)
{
	if (v >= 32767.0f)
		return 32767;
	if (v <= -32768.0f)
		return -32768;
	return (int16_t)lrintf(v);
}

/* Windowed-sinc prototype at the common rate, `up` times the input's. The DC
 * gain of `up` compensates the zero-stuffing. */
static void design(ardop_resampler *rs)
{
	double gain = (double)rs->up;
	/* The common rate is `term` times the slower side's, so relative to it
	 * the edge is always the same fraction. */
	double term = (double)(rs->ntaps - 1u) / 24.0;
	double fcn = ARDOP_RESAMPLE_FC / ARDOP_RESAMPLE_MODEM_RATE / term;
	double centre = (double)(rs->ntaps - 1u) / 2.0;
	double i0b = bessel_i0(ARDOP_RESAMPLE_BETA);

	double sum = 0.0;
	for (unsigned i = 0; i < rs->ntaps; i++) {
		double t = (double)i - centre;
		double u = t / centre;                  /* -1 .. +1 */
		double w = bessel_i0(ARDOP_RESAMPLE_BETA * sqrt(1.0 - u * u)) / i0b;
		double v = 2.0 * fcn * sinc_pi(2.0 * fcn * t) * w;
		rs->h[i] = (float)v;
		sum += v;
	}
	/* Force exact unity (or `gain`) at DC. The analytic sum is close but not
	 * exact once windowed and truncated, and a DC error is a level error on
	 * every sample. */
	double scale = gain / sum;
	for (unsigned i = 0; i < rs->ntaps; i++)
		rs->h[i] = (float)((double)rs->h[i] * scale);
}

static unsigned gcd(unsigned a, unsigned b)
{
	while (b) {
		unsigned r = a % b;
		a = b;
		b = r;
	}
	return a;
}

bool ardop_resample_init(ardop_resampler *rs, ardop_resample_dir dir,
			 unsigned device_rate)
{
	const unsigned modem = ARDOP_RESAMPLE_MODEM_RATE;
	if (!rs || device_rate < ARDOP_RESAMPLE_MIN_RATE
	    || device_rate > modem * ARDOP_RESAMPLE_MAX_M)
		return false;

	unsigned g = gcd(device_rate, modem);
	unsigned dev = device_rate / g, mod = modem / g;
	unsigned term = dev > mod ? dev : mod;
	if (term > ARDOP_RESAMPLE_MAX_TERM)
		return false;

	memset(rs, 0, sizeof(*rs));
	rs->dir = dir;
	rs->up = (dir == ARDOP_RESAMPLE_DECIMATE) ? mod : dev;
	rs->down = (dir == ARDOP_RESAMPLE_DECIMATE) ? dev : mod;

	/* Identity. No rate change means nothing to alias and nothing to image,
	 * so a native 12 kHz device is passed through untouched and cannot be
	 * perturbed by anything in this file. */
	if (term == 1u)
		return true;

	/* Polyphase: the history is at the input rate, and each output uses
	 * every `up`th tap. */
	rs->ntaps = ARDOP_RESAMPLE_TAPS(term);
	rs->nhist = (rs->ntaps + rs->up - 1u) / rs->up;
	design(rs);
	return true;
}

void ardop_resample_reset(ardop_resampler *rs)
{
	memset(rs->hist, 0, sizeof(rs->hist));
	rs->hpos = 0u;
	rs->phase = 0u;
}

/* Append one input sample. Written twice so that the window of the last nhist
 * samples is always contiguous at &hist[hpos] -- oldest first, newest last --
 * and the inner loops need no modulo. */
static void push(ardop_resampler *rs, float x)
{
	rs->hist[rs->hpos] = x;
	rs->hist[rs->hpos + rs->nhist] = x;
	rs->hpos = (rs->hpos + 1u == rs->nhist) ? 0u : rs->hpos + 1u;
}

size_t ardop_resample(ardop_resampler *rs, const int16_t *in, size_t n,
		      int16_t *out)
{
	if (rs->ntaps == 0u) {
		memcpy(out, in, n * sizeof(*out));
		return n;
	}

	/* Outputs fall every `down` steps of a clock on which inputs fall every
	 * `up`. `phase` is where the next output lands after the newest input, so
	 *     y = sum_j h[phase + j*up] * x[newest - j]
	 * Decimating by a whole m, that puts the output on the *first* sample of
	 * each group of m. */
	size_t w = 0;
	for (size_t k = 0; k < n; k++) {
		push(rs, (float)in[k]);
		const float *newest = &rs->hist[rs->hpos + rs->nhist - 1u];
		for (; rs->phase < rs->up; rs->phase += rs->down) {
			const float *x = newest;
			float acc = 0.0f;
			for (unsigned i = rs->phase; i < rs->ntaps; i += rs->up)
				acc += rs->h[i] * *x--;
			out[w++] = sat16(acc);
		}
		rs->phase -= rs->up;
	}
	return w;
}

size_t ardop_resample_out_for(const ardop_resampler *rs, size_t n)
{
	size_t span = n * rs->up;
	return span <= rs->phase ? 0u
				 : (span - rs->phase + rs->down - 1u) / rs->down;
}

size_t ardop_resample_in_for(const ardop_resampler *rs, size_t out_max)
{
	return (out_max * rs->down + rs->phase) / rs->up;
}

size_t ardop_resample_pending(const ardop_resampler *rs)
{
	if (rs->ntaps == 0u)
		return 0u;
	/* Group delay is (ntaps - 1) / 2 steps of the common rate, and outputs
	 * are `down` steps apart. */
	return ((rs->ntaps - 1u) / 2u + rs->down - 1u) / rs->down;
}

size_t ardop_resample_flush(ardop_resampler *rs, int16_t *out, size_t max)
{
	size_t pending = ardop_resample_pending(rs);
	if (pending == 0u)
		return 0u;
	if (pending > max)
		pending = max;

	/* Run zeros through until the delay line has been pushed out. One input
	 * yields at most ceil(up / down) outputs, which the maximum rate bounds. */
	const int16_t zero = 0;
	int16_t tmp[ARDOP_RESAMPLE_MAX_M];
	size_t w = 0;
	while (w < pending) {
		size_t got = ardop_resample(rs, &zero, 1u, tmp);
		for (size_t i = 0; i < got && w < pending; i++)
			out[w++] = tmp[i];
	}

	ardop_resample_reset(rs);
	return w;
}
