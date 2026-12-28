/* SPDX-License-Identifier: MIT */
#ifndef ARDOP_SHELL_RESAMPLE_H_
#define ARDOP_SHELL_RESAMPLE_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @file resample.h
 * @brief Anti-aliased rate conversion between a device and the modem.
 *
 * Sound cards do not generally run at 12000 Hz. Windows shared-mode WASAPI
 * hands you the mix format, Android will not give you 12000 Hz at all, some
 * radios' USB codecs offer 44100 Hz and nothing else, and on Linux only the
 * ALSA `plug` layer hides it -- at the cost of a resampler whose quality varies
 * by configuration. So conversion is ours to do
 * ([analysis/15](../analysis/15-platform-audio-and-ptt.md) §5).
 *
 * **Only fixed ratios, deliberately.** [analysis/06](../analysis/06-target-architecture.md)
 * Rule 2 makes the sample clock *the* protocol clock. 48000 -> 12000 is exactly
 * 4:1 and 44100 -> 12000 is exactly 147:40, forever: N device samples always
 * become N * up / down modem samples, to within the one in progress. If the
 * card really runs at 44097 Hz the modem runs at 11999.2 Hz and every protocol
 * deadline stretches by the same 0.007%, which is the property that dissolved
 * `FixTiming`. What would break it is a ratio *adjusted at run time* to track a
 * second clock, and nothing here does that (analysis/15 amendment 32).
 *
 * **The anti-alias filter is not optional.** Taking every fourth sample of a
 * 48 kHz stream folds everything from 6 kHz to 24 kHz into the passband -- noise
 * added directly to the busy detector's spectrum and the demodulator's S/N
 * estimate, on every platform that resamples. The transmit direction needs the
 * mirror image or we radiate images of our own signal.
 *
 * Pure: no I/O, no clock, no globals, no allocation. Unit-tested in
 * `test/core/test_resample.c` like the rest of that set.
 */

/** @brief Lowest device rate. Below this the ARDOP passband does not fit. */
#define ARDOP_RESAMPLE_MIN_RATE 8000u

/** @brief Highest device rate over the modem rate (768000 Hz / 12000 Hz). */
#define ARDOP_RESAMPLE_MAX_M 64u

/** @brief Largest term of the reduced ratio. 44100 needs 147, 705600 needs 294. */
#define ARDOP_RESAMPLE_MAX_TERM 320u

/** @brief Prototype length: 24 samples of the slower side, at the common rate. */
#define ARDOP_RESAMPLE_TAPS(term) (24u * (unsigned)(term) + 1u)

/** @brief Prototype length at ::ARDOP_RESAMPLE_MAX_TERM. */
#define ARDOP_RESAMPLE_MAX_TAPS ARDOP_RESAMPLE_TAPS(ARDOP_RESAMPLE_MAX_TERM)

/** @brief Input samples one output can depend on, at worst. */
#define ARDOP_RESAMPLE_MAX_HIST ARDOP_RESAMPLE_TAPS(ARDOP_RESAMPLE_MAX_M)

/** @brief Which way the converter runs. */
typedef enum {
	ARDOP_RESAMPLE_DECIMATE,     /**< Device -> modem. */
	ARDOP_RESAMPLE_INTERPOLATE   /**< Modem -> device. */
} ardop_resample_dir;

/**
 * @brief One direction of conversion. Zero-initialise then ::ardop_resample_init.
 *
 * Two of these live in a backend: one decimating capture, one interpolating
 * playback. They do not share state.
 */
typedef struct {
	ardop_resample_dir dir;
	unsigned up;       /**< The ratio in lowest terms: `up` samples out ... */
	unsigned down;     /**< ... for every `down` in. */
	unsigned ntaps;    /**< Prototype length, at `up` times the input rate. */
	unsigned nhist;    /**< History depth in samples at the *input* rate. */
	float h[ARDOP_RESAMPLE_MAX_TAPS];   /**< Prototype low-pass. */
	/* Written twice, at i and i+nhist, so any window of nhist samples is
	 * contiguous and the inner loop needs no modulo. */
	float hist[2 * ARDOP_RESAMPLE_MAX_HIST];
	unsigned hpos;     /**< Next write index, 0..nhist-1. */
	unsigned phase;    /**< Next output, in 1/`up` input samples past the
			    *   next input. Integer, so it never drifts. */
} ardop_resampler;

/**
 * @brief Build the filter for a device at @p device_rate and clear the delay line.
 *
 * At 12000 Hz this is the identity: ::ardop_resample copies bit-for-bit, so a
 * native 12 kHz device pays nothing and cannot be perturbed.
 *
 * @return false if the rate is outside ::ARDOP_RESAMPLE_MIN_RATE to 768000, or
 *         is an odd one whose reduced ratio exceeds ::ARDOP_RESAMPLE_MAX_TERM.
 *         Every rate sound hardware is built for is accepted.
 */
bool ardop_resample_init(ardop_resampler *rs, ardop_resample_dir dir,
			 unsigned device_rate);

/**
 * @brief Convert @p n input samples into @p out.
 *
 * Any @p n will do; the position between samples carries over to the next call,
 * so how a stream is cut into calls does not change what comes out. @p out must
 * have room for ::ardop_resample_out_for (@p n); @p in and @p out must not
 * overlap.
 *
 * @return Samples written to @p out.
 */
size_t ardop_resample(ardop_resampler *rs, const int16_t *in, size_t n,
		      int16_t *out);

/** @brief Output samples the next @p n input samples will yield. */
size_t ardop_resample_out_for(const ardop_resampler *rs, size_t n);

/** @brief Largest input count that yields at most @p out_max output samples. */
size_t ardop_resample_in_for(const ardop_resampler *rs, size_t out_max);

/**
 * @brief Push the delay line out and reset.
 *
 * **This is a tail-cut hazard in its own right.** A linear-phase FIR holds
 * `(ntaps - 1) / 2` samples of group delay, so when a transmission ends, that
 * much audio has been handed to ::ardop_resample and has *not* come out the
 * other side. A backend that unkeys PTT without flushing first clips the end of
 * every frame -- separately from, and in addition to, the playback ring not
 * having drained. Call this before waiting on the ring.
 *
 * @return Samples written to @p out (at most @p max).
 */
size_t ardop_resample_flush(ardop_resampler *rs, int16_t *out, size_t max);

/** @brief Output samples ::ardop_resample_flush would produce given room. */
size_t ardop_resample_pending(const ardop_resampler *rs);

/** @brief Clear the delay line without emitting it (PTT key, device restart). */
void ardop_resample_reset(ardop_resampler *rs);

#endif /* ARDOP_SHELL_RESAMPLE_H_ */
