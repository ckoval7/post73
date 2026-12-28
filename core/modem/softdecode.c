/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "modem/softdecode.h"

#include <math.h>
#include <string.h>

#include "codec/crc.h"

static const float TWO_PI = 6.2831853f;

/* ln I0(x), good to about 0.01, without overflowing for large x. */
static float ln_bessel_i0(float x)
{
	if (x < 1.0f)
		return x * x * 0.25f * (1.0f - x * x * 0.0625f);
	return x - 0.5f * logf(TWO_PI * x)
	       + logf(1.0f + 0.125f / x + 0.0703f / (x * x));
}

/* Normalise v[0..n-1] from log-likelihoods to probabilities in p. */
static void to_probabilities(const float *v, float *p, int n)
{
	float top = v[0], sum = 0;

	for (int i = 1; i < n; i++)
		top = v[i] > top ? v[i] : top;
	for (int i = 0; i < n; i++) {
		p[i] = expf(v[i] - top);
		sum += p[i];
	}
	for (int i = 0; i < n; i++)
		p[i] /= sum;
}

/* --- 4FSK ------------------------------------------------------------------ */

/* How fast the signal strength may change, per symbol. */
#define FSK_MEMORY 0.90f

/*
 * out[i] becomes sum(num) / sum(den) around symbol i, nearby symbols counting
 * most. The prior is what to assume where there is nothing to go on.
 */
static void smooth_ratio(const float *num, const float *den, float *out,
			 int count, float prior, float prior_wt)
{
	float upto[ARDOP_SOFT_MAX_SYMBOLS];
	float n = 0, d = 0;

	if (count < 1 || count > ARDOP_SOFT_MAX_SYMBOLS)
		return;
	for (int i = 0; i < count; i++) {   /* everything up to and including i */
		n = n * FSK_MEMORY + num[i];
		d = d * FSK_MEMORY + den[i];
		out[i] = n;
		upto[i] = d;
	}
	n = 0;
	d = 0;
	for (int i = count - 1; i >= 0; i--) {   /* everything after i */
		out[i] = (out[i] + n + prior * prior_wt)
			 / (upto[i] + d + prior_wt);
		n = (n + num[i]) * FSK_MEMORY;
		d = (d + den[i]) * FSK_MEMORY;
	}
}

void ardop_soft_fsk(const int32_t *energy, int nsym, float *llr)
{
	float p[ARDOP_SOFT_MAX_SYMBOLS][4];
	float num[ARDOP_SOFT_MAX_SYMBOLS], den[ARDOP_SOFT_MAX_SYMBOLS];
	float sig[4][ARDOP_SOFT_MAX_SYMBOLS];
	float m[4];

	if (nsym < 1)
		return;
	if (nsym > ARDOP_SOFT_MAX_SYMBOLS)
		nsym = ARDOP_SOFT_MAX_SYMBOLS;

	/* Start by believing the strongest tone. */
	for (int i = 0; i < nsym; i++) {
		const int32_t *e = &energy[4 * i];
		int best = 0;

		for (int t = 1; t < 4; t++)
			best = e[t] > e[best] ? t : best;
		for (int t = 0; t < 4; t++)
			p[i][t] = t == best ? 1.0f : 0.0f;
	}

	for (int pass = 0; pass < 4; pass++) {
		/* Noise: what the tones not sent hold, on average. */
		float noise = 0, noise_wt = 1e-6f, total = 0, total_wt = 1e-6f;

		for (int i = 0; i < nsym; i++)
			for (int t = 0; t < 4; t++) {
				float e = (float)energy[4 * i + t];

				noise += (1 - p[i][t]) * e;
				noise_wt += 1 - p[i][t];
				total += p[i][t] * e;
				total_wt += p[i][t];
			}
		noise = noise / noise_wt + 1.0f;
		float mean = total / total_wt;

		/* Strength of each tone along the frame: a fade can take one
		 * tone and leave its neighbour. Each leans on the average of
		 * all four, because a tone is only sent now and then. */
		float all[ARDOP_SOFT_MAX_SYMBOLS];
		for (int i = 0; i < nsym; i++) {
			num[i] = 0;
			for (int t = 0; t < 4; t++)
				num[i] += p[i][t] * (float)energy[4 * i + t];
			den[i] = 1;
		}
		smooth_ratio(num, den, all, nsym, mean, 1.0f);
		for (int t = 0; t < 4; t++) {
			for (int i = 0; i < nsym; i++) {
				num[i] = p[i][t] * ((float)energy[4 * i + t]
						    - all[i]);
				den[i] = p[i][t];
			}
			smooth_ratio(num, den, sig[t], nsym, 0, 2.0f);
			for (int i = 0; i < nsym; i++) {
				sig[t][i] += all[i] - noise;
				if (sig[t][i] < 0.1f * noise)
					sig[t][i] = 0.1f * noise;
			}
		}

		for (int i = 0; i < nsym; i++) {
			for (int t = 0; t < 4; t++) {
				float s = sig[t][i] / noise;
				float e = (float)energy[4 * i + t] / noise;

				m[t] = ln_bessel_i0(2 * sqrtf(s * e)) - s;
			}
			to_probabilities(m, p[i], 4);
			if (pass == 3)
				for (int t = 0; t < 4; t++)
					llr[4 * i + t] += m[t];
		}
	}
}

/* --- PSK and 16QAM ---------------------------------------------------------- */

/* How fast the path may change, per 10 ms symbol. */
#define PSK_MEMORY 0.80f

static ardop_cplx mul_conj(ardop_cplx a, ardop_cplx b)
{
	return (ardop_cplx){a.re * b.re + a.im * b.im,
			    a.im * b.re - a.re * b.im};
}

static ardop_cplx rotate(ardop_cplx a, float ang)
{
	float c = cosf(ang), s = sinf(ang);

	return (ardop_cplx){a.re * c - a.im * s, a.re * s + a.im * c};
}

/* Leftover tuning error, as radians per symbol. */
static float phase_step_error(const ardop_cplx *z, int count, int order)
{
	float re = 0, im = 0;

	for (int i = 1; i < count; i++) {
		ardop_cplx d = mul_conj(z[i], z[i - 1]);
		float mag = sqrtf(d.re * d.re + d.im * d.im);
		float ang = atan2f(d.im, d.re) * (float)order;

		re += mag * cosf(ang);
		im += mag * sinf(ang);
	}
	return atan2f(im, re) / (float)order;
}

/* 1.2 degrees per symbol: a third of a hertz. */
#define TURN_STEP 0.021f

/*
 * Walk forward from the reference symbol, undoing `turn` radians per symbol and
 * taking each phase nearest to where the symbols so far say the path is.
 * y becomes the symbols without the turn, u the same without the data as well.
 * Returns how well each symbol agreed with the ones before it.
 */
static float walk(const ardop_cplx *z, ardop_cplx *y, ardop_cplx *u, int count,
		  float turn, int order, const float *cs, const float *sn)
{
	ardop_cplx track = {0, 0};
	float fit = 0;

	for (int i = 0; i < count; i++) {
		int k = 0;

		y[i] = rotate(z[i], -turn * (float)i);
		if (i > 0) {
			ardop_cplx d = mul_conj(y[i], track);

			k = (int)lrintf(atan2f(d.im, d.re) * (float)order
					/ TWO_PI);
			k = (k + order) % order;
		}
		u[i] = (ardop_cplx){y[i].re * cs[k] + y[i].im * sn[k],
				    y[i].im * cs[k] - y[i].re * sn[k]};
		fit += (u[i].re * track.re + u[i].im * track.im)
		       / (sqrtf(track.re * track.re + track.im * track.im)
			  + 1.0f);
		track.re = track.re * PSK_MEMORY + u[i].re;
		track.im = track.im * PSK_MEMORY + u[i].im;
	}
	return fit;
}

void ardop_soft_psk(const ardop_cplx *z, int nsym, int order, bool qam,
		    float *llr)
{
	enum { MAX = 520 };
	ardop_cplx y[MAX + 1], u[MAX + 1], h[MAX + 1];
	float p[MAX + 1][8], big[MAX + 1][8], small[MAX + 1][8];
	float step = TWO_PI / (float)order;
	float cs[8] = {0}, sn[8] = {0};
	int count = nsym + 1;
	int levels = qam ? 2 : 1;

	if (nsym < 1 || count > MAX + 1 || order < 2 || order > 8)
		return;
	for (int k = 0; k < order; k++) {
		cs[k] = cosf(step * (float)k);
		sn[k] = sinf(step * (float)k);
	}

	/* First guess. The tuning error comes out of single steps only roughly,
	 * so try a few turns either side of it and keep the one that lets the
	 * symbols agree best. */
	float err = phase_step_error(z, count, order), best_fit = -1, best = err;
	for (int t = -4; t <= 4; t++) {
		float turn = err + (float)t * TURN_STEP;
		float fit = walk(z, y, u, count, turn, order, cs, sn);

		if (fit > best_fit) {
			best_fit = fit;
			best = turn;
		}
	}
	walk(z, y, u, count, best, order, cs, sn);

	float weight[MAX + 1];
	for (int i = 0; i < count; i++)
		weight[i] = 1.0f;

	for (int pass = 0; pass < 4; pass++) {
		/* The path at each symbol, from its neighbours but not itself. */
		float nr = 0, ni = 0, nw = 0;
		float wsum[MAX + 1];

		for (int i = 0; i < count; i++) {
			h[i] = (ardop_cplx){nr, ni};
			wsum[i] = nw;
			nr = (nr + u[i].re) * PSK_MEMORY;
			ni = (ni + u[i].im) * PSK_MEMORY;
			nw = (nw + weight[i]) * PSK_MEMORY;
		}
		nr = ni = nw = 0;
		float resid = 0, resid_wt = 0;
		for (int i = count - 1; i >= 0; i--) {
			float w = wsum[i] + nw + 1e-3f;

			h[i].re = (h[i].re + nr) / w;
			h[i].im = (h[i].im + ni) / w;
			nr = (nr + u[i].re) * PSK_MEMORY;
			ni = (ni + u[i].im) * PSK_MEMORY;
			nw = (nw + weight[i]) * PSK_MEMORY;

			float er = u[i].re - weight[i] * h[i].re;
			float ei = u[i].im - weight[i] * h[i].im;
			resid += er * er + ei * ei;
			resid_wt += 1;
		}
		float noise = resid / resid_wt + 1.0f;

		/* How likely each absolute phase (and ring) is. */
		for (int i = 0; i < count; i++) {
			float full[16], prob[16];

			for (int k = 0; k < order; k++) {
				/* h rotated to phase k, projected on y */
				float hr = h[i].re * cs[k] - h[i].im * sn[k];
				float hi = h[i].re * sn[k] + h[i].im * cs[k];
				float dot = y[i].re * hr + y[i].im * hi;
				float pow_h = hr * hr + hi * hi;

				full[k] = (2 * dot - pow_h) / noise;
				if (qam)
					full[order + k] =
						(dot - 0.25f * pow_h) / noise;
			}
			to_probabilities(full, prob, order * levels);
			float er = 0, ei = 0, ew = 0;
			for (int k = 0; k < order; k++) {
				float a = prob[k];
				float b = qam ? prob[order + k] : 0;

				big[i][k] = a;
				small[i][k] = b;
				p[i][k] = a + b;
				er += (a + 0.5f * b) * cs[k];
				ei += (a + 0.5f * b) * sn[k];
				ew += a + 0.25f * b;
			}
			u[i] = (ardop_cplx){y[i].re * er + y[i].im * ei,
					    y[i].im * er - y[i].re * ei};
			weight[i] = ew;
		}

		/* Now that the data is mostly known, the leftover tuning error
		 * shows up as a slow turn that can be measured over a longer
		 * stretch, and so more finely. */
		if (pass < 2) {
			int lag = pass == 0 ? 4 : 16;
			float re = 0, im = 0;

			for (int i = lag; i < count; i++) {
				ardop_cplx d = mul_conj(u[i], u[i - lag]);

				re += d.re;
				im += d.im;
			}
			float turn = atan2f(im, re) / (float)lag;
			for (int i = 0; i < count; i++) {
				y[i] = rotate(y[i], -turn * (float)i);
				u[i] = rotate(u[i], -turn * (float)i);
			}
		}
	}

	/* The data is the step from one symbol to the next. */
	for (int i = 1; i < count; i++) {
		float *out = &llr[(i - 1) * order * levels];

		for (int k = 0; k < order; k++) {
			float sa = 1e-12f, sb = 1e-12f;

			for (int a = 0; a < order; a++) {
				int b = (a + k) % order;

				sa += p[i - 1][a] * big[i][b];
				sb += p[i - 1][a] * small[i][b];
			}
			out[k] += logf(sa);
			if (qam)
				out[order + k] += logf(sb);
		}
	}
}

/* --- Reed-Solomon with the doubt kept --------------------------------------- */

enum {
	MAX_BLOCK = 255,
	MAX_FLIPS = 8,
	MAX_FLIP_PARITY = 16,
};

struct block {
	const ardop_rs *rs;
	int data_len, rs_len, total;
	uint8_t frame_type;
	uint8_t order[MAX_BLOCK];   /* byte positions, least certain first */
	uint8_t *out;
	const float *llr;
	int bits;
	float max_doubt;
};

/*
 * How far a block is from what was heard: the log-likelihood it gives up
 * against the best guess at each symbol, averaged over the symbols.
 */
static float doubt(const struct block *b, const uint8_t *block)
{
	int nsym = b->total * 8 / b->bits;
	int size = 1 << b->bits;
	float sum = 0;

	for (int s = 0; s < nsym; s++) {
		const float *v = &b->llr[s * size];
		float top = v[0];
		int sent = 0;

		for (int j = 0; j < b->bits; j++) {
			int pos = s * b->bits + j;

			sent = sent * 2 + ((block[pos / 8] >> (7 - pos % 8)) & 1);
		}
		for (int k = 1; k < size; k++)
			top = v[k] > top ? v[k] : top;
		sum += top - v[sent];
	}
	return sum / (float)nsym;
}

/* Correct one candidate with its `erase` least certain bytes ignored. */
static bool try_candidate(const struct block *b, const uint8_t *cand, int erase)
{
	uint8_t work[MAX_BLOCK];

	memcpy(work, cand, sizeof(work));   /* cand is as long */
	if (ardop_rs_correct_erasures(b->rs, work, b->total, b->rs_len,
				      b->order, erase) < 0)
		return false;
	if (work[0] > b->data_len
	    || !ardop_crc16_trailer_ok(work, (size_t)(b->data_len + 1),
				       b->frame_type, &work[b->data_len + 1])
	    || doubt(b, work) > b->max_doubt)
		return false;
	memcpy(b->out, work, (size_t)b->total);
	return true;
}

/* XOR a symbol's bits into a block, first symbol in the top bits. */
static void xor_symbol(uint8_t *block, int total, int sym, int bits,
		       unsigned value)
{
	for (int j = 0; j < bits; j++) {
		int pos = sym * bits + j;

		if ((value >> (bits - 1 - j)) & 1u && pos / 8 < total)
			block[pos / 8] ^= (uint8_t)(0x80u >> (pos % 8));
	}
}

/*
 * Trying many candidates gives a wrong one many chances at the 16-bit CRC, so
 * the block also has to be a likely one. Measured on simulated fading paths,
 * these limits turn away 1 to 3 in 100 right blocks. Of the wrong ones they turn
 * away 4 in 5 with the shortest parity, and nearly all with more.
 * The shortest parity corrects so easily that it gets the strictest limit.
 */
static float max_doubt(int bits, int rs_len)
{
	if (bits > 3)
		return 0.5f;
	return rs_len <= 4 ? 0.20f : 0.25f;
}

bool ardop_soft_rs_decode(const ardop_rs *rs, const float *llr, int bits,
			  int data_len, int rs_len, uint8_t frame_type,
			  uint8_t *raw)
{
	struct block b = {.rs = rs, .data_len = data_len, .rs_len = rs_len,
			  .total = data_len + rs_len + 3,
			  .frame_type = frame_type, .out = raw,
			  .llr = llr, .bits = bits,
			  .max_doubt = max_doubt(bits, rs_len)};
	uint8_t hard[MAX_BLOCK] = {0};
	float byte_margin[MAX_BLOCK];
	int nsym = b.total * 8 / bits;
	int size = 1 << bits;
	int flip_sym[MAX_FLIPS];
	unsigned flip_val[MAX_FLIPS];
	float flip_margin[MAX_FLIPS] = {0};
	int flips = 0;

	if (data_len < 1 || rs_len < 1 || b.total > MAX_BLOCK || bits < 2
	    || bits > 4)
		return false;
	for (int i = 0; i < MAX_BLOCK; i++)
		byte_margin[i] = 1e9f;

	for (int s = 0; s < nsym; s++) {
		const float *v = &llr[s * size];
		int best = v[1] > v[0] ? 1 : 0;
		int next = 1 - best;

		for (int k = 2; k < size; k++) {
			if (v[k] > v[best]) {
				next = best;
				best = k;
			} else if (v[k] > v[next]) {
				next = k;
			}
		}
		float margin = v[best] - v[next];

		xor_symbol(hard, b.total, s, bits, (unsigned)best);
		for (int pos = s * bits / 8; pos <= (s * bits + bits - 1) / 8;
		     pos++)
			if (margin < byte_margin[pos])
				byte_margin[pos] = margin;

		/* Keep the MAX_FLIPS least certain symbols, sorted. */
		if (flips == MAX_FLIPS && margin >= flip_margin[flips - 1])
			continue;
		int at = flips < MAX_FLIPS ? flips++ : flips - 1;
		while (at > 0 && flip_margin[at - 1] > margin) {
			flip_sym[at] = flip_sym[at - 1];
			flip_val[at] = flip_val[at - 1];
			flip_margin[at] = flip_margin[at - 1];
			at--;
		}
		flip_sym[at] = s;
		flip_val[at] = (unsigned)(best ^ next);
		flip_margin[at] = margin;
	}

	for (int i = 0; i < b.total; i++) {
		int at = i;

		while (at > 0 && byte_margin[b.order[at - 1]] > byte_margin[i]) {
			b.order[at] = b.order[at - 1];
			at--;
		}
		b.order[at] = (uint8_t)i;
	}

	/* Erasing as many bytes as there is parity would make anything fit. */
	for (int erase = 0; erase < rs_len; erase += 2)
		if (try_candidate(&b, hard, erase))
			return true;

	/* Swapping symbols helps where there is little parity. With more of it,
	 * erasing does the job, and trying swaps would only take time. */
	if (rs_len > MAX_FLIP_PARITY)
		return false;
	for (unsigned pattern = 1; pattern < (1u << flips); pattern++) {
		uint8_t cand[MAX_BLOCK];

		memcpy(cand, hard, sizeof(cand));
		for (int f = 0; f < flips; f++)
			if ((pattern >> f) & 1u)
				xor_symbol(cand, b.total, flip_sym[f], bits,
					   flip_val[f]);
		if (try_candidate(&b, cand, 0))
			return true;
	}
	return false;
}
