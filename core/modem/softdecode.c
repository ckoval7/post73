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
	float top = v[0];
	float sum = 0;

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
	float n = 0;
	float d = 0;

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

/* What is believed about a 4FSK frame, better with every pass. */
struct fsk {
	const int32_t *energy;
	int nsym;
	float p[ARDOP_SOFT_MAX_SYMBOLS][4];     /* how likely each tone is */
	float sig[4][ARDOP_SOFT_MAX_SYMBOLS];   /* strength of each tone */
	float noise;
};

/*
 * Noise is what the tones not sent hold, on average. Returns the average of the
 * tones that were sent.
 */
static float fsk_noise(struct fsk *f)
{
	float noise = 0;
	float noise_wt = 1e-6f;
	float total = 0;
	float total_wt = 1e-6f;

	for (int i = 0; i < f->nsym; i++)
		for (int t = 0; t < 4; t++) {
			float e = (float)f->energy[4 * i + t];

			noise += (1 - f->p[i][t]) * e;
			noise_wt += 1 - f->p[i][t];
			total += f->p[i][t] * e;
			total_wt += f->p[i][t];
		}
	f->noise = noise / noise_wt + 1.0f;
	return total / total_wt;
}

/*
 * Strength of each tone along the frame: a fade can take one tone and leave its
 * neighbour. Each leans on the average of all four, because a tone is only sent
 * now and then.
 */
static void fsk_strengths(struct fsk *f, float mean)
{
	float num[ARDOP_SOFT_MAX_SYMBOLS];
	float den[ARDOP_SOFT_MAX_SYMBOLS];
	float all[ARDOP_SOFT_MAX_SYMBOLS];
	const float least = 0.1f * f->noise;

	for (int i = 0; i < f->nsym; i++) {
		num[i] = 0;
		for (int t = 0; t < 4; t++)
			num[i] += f->p[i][t] * (float)f->energy[4 * i + t];
		den[i] = 1;
	}
	smooth_ratio(num, den, all, f->nsym, mean, 1.0f);
	for (int t = 0; t < 4; t++) {
		float *sig = f->sig[t];

		for (int i = 0; i < f->nsym; i++) {
			num[i] = f->p[i][t]
				 * ((float)f->energy[4 * i + t] - all[i]);
			den[i] = f->p[i][t];
		}
		smooth_ratio(num, den, sig, f->nsym, 0, 2.0f);
		for (int i = 0; i < f->nsym; i++) {
			sig[i] += all[i] - f->noise;
			sig[i] = sig[i] < least ? least : sig[i];
		}
	}
}

/* Log-likelihood of each tone of symbol i. */
static void fsk_likelihoods(const struct fsk *f, int i, float *m)
{
	for (int t = 0; t < 4; t++) {
		float s = f->sig[t][i] / f->noise;
		float e = (float)f->energy[4 * i + t] / f->noise;

		m[t] = ln_bessel_i0(2 * sqrtf(s * e)) - s;
	}
}

void ardop_soft_fsk(const int32_t *energy, int nsym, float *llr)
{
	struct fsk f;
	float m[4];

	if (nsym < 1)
		return;
	if (nsym > ARDOP_SOFT_MAX_SYMBOLS)
		nsym = ARDOP_SOFT_MAX_SYMBOLS;
	f.energy = energy;
	f.nsym = nsym;

	/* Start by believing the strongest tone. */
	for (int i = 0; i < nsym; i++) {
		const int32_t *e = &energy[4 * i];
		int best = 0;

		for (int t = 1; t < 4; t++)
			best = e[t] > e[best] ? t : best;
		for (int t = 0; t < 4; t++)
			f.p[i][t] = t == best ? 1.0f : 0.0f;
	}

	for (int pass = 0; pass < 4; pass++) {
		fsk_strengths(&f, fsk_noise(&f));
		for (int i = 0; i < nsym; i++) {
			fsk_likelihoods(&f, i, m);
			to_probabilities(m, f.p[i], 4);
		}
	}
	for (int i = 0; i < nsym; i++) {
		fsk_likelihoods(&f, i, m);
		for (int t = 0; t < 4; t++)
			llr[4 * i + t] += m[t];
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
	float c = cosf(ang);
	float s = sinf(ang);

	return (ardop_cplx){a.re * c - a.im * s, a.re * s + a.im * c};
}

/* Leftover tuning error, as radians per symbol. */
static float phase_step_error(const ardop_cplx *z, int count, int order)
{
	float re = 0;
	float im = 0;

	for (int i = 1; i < count; i++) {
		ardop_cplx d = mul_conj(z[i], z[i - 1]);
		float mag = sqrtf(d.re * d.re + d.im * d.im);
		float ang = atan2f(d.im, d.re) * (float)order;

		re += mag * cosf(ang);
		im += mag * sinf(ang);
	}
	return atan2f(im, re) / (float)order;
}

/* Most symbols a carrier can have, with the reference symbol. */
#define PSK_MAX_SYMBOLS 521

/* What is believed about one PSK or 16QAM carrier, better with every pass. */
struct psk {
	int count;                           /* symbols, with the reference */
	int order;                           /* phases */
	bool qam;                            /* two rings instead of one */
	float cs[8];
	float sn[8];
	ardop_cplx y[PSK_MAX_SYMBOLS];       /* symbols, tuning error undone */
	ardop_cplx u[PSK_MAX_SYMBOLS];       /* the same without the data */
	ardop_cplx h[PSK_MAX_SYMBOLS];       /* the path */
	float weight[PSK_MAX_SYMBOLS];
	float p[PSK_MAX_SYMBOLS][8];         /* how likely each phase is */
	float big[PSK_MAX_SYMBOLS][8];       /* ... on the outer ring */
	float small[PSK_MAX_SYMBOLS][8];     /* ... on the inner ring */
};

/* 1.2 degrees per symbol: a third of a hertz. */
#define TURN_STEP 0.021f

/*
 * Walk forward from the reference symbol, undoing `turn` radians per symbol and
 * taking each phase nearest to where the symbols so far say the path is.
 * Fills in y and u. Returns how well each symbol agreed with the ones before.
 */
static float walk(struct psk *s, const ardop_cplx *z, float turn)
{
	ardop_cplx track = {0, 0};
	float fit = 0;

	for (int i = 0; i < s->count; i++) {
		ardop_cplx y = rotate(z[i], -turn * (float)i);
		int k = 0;

		if (i > 0) {
			ardop_cplx d = mul_conj(y, track);

			k = (int)lrintf(atan2f(d.im, d.re) * (float)s->order
					/ TWO_PI);
			k = (k + s->order) % s->order;
		}
		ardop_cplx u = {y.re * s->cs[k] + y.im * s->sn[k],
				y.im * s->cs[k] - y.re * s->sn[k]};
		fit += (u.re * track.re + u.im * track.im)
		       / (sqrtf(track.re * track.re + track.im * track.im)
			  + 1.0f);
		track.re = track.re * PSK_MEMORY + u.re;
		track.im = track.im * PSK_MEMORY + u.im;
		s->y[i] = y;
		s->u[i] = u;
	}
	return fit;
}

/*
 * First guess. The tuning error comes out of single steps only roughly, so try a
 * few turns either side of it and keep the one that lets the symbols agree best.
 */
static void psk_first_guess(struct psk *s, const ardop_cplx *z)
{
	float err = phase_step_error(z, s->count, s->order);
	float best_fit = -1;
	float best = err;

	for (int t = -4; t <= 4; t++) {
		float turn = err + (float)t * TURN_STEP;
		float fit = walk(s, z, turn);

		if (fit > best_fit) {
			best_fit = fit;
			best = turn;
		}
	}
	(void)walk(s, z, best);
	for (int i = 0; i < s->count; i++)
		s->weight[i] = 1.0f;
}

/*
 * The path at each symbol, from its neighbours but not itself. Returns the noise
 * that leaves.
 */
static float psk_path(struct psk *s)
{
	const int count = s->count;
	float wsum[PSK_MAX_SYMBOLS];
	ardop_cplx near = {0, 0};
	float near_wt = 0;
	float resid = 0;
	float resid_wt = 0;

	for (int i = 0; i < count; i++) {
		s->h[i] = near;
		wsum[i] = near_wt;
		near.re = (near.re + s->u[i].re) * PSK_MEMORY;
		near.im = (near.im + s->u[i].im) * PSK_MEMORY;
		near_wt = (near_wt + s->weight[i]) * PSK_MEMORY;
	}
	near = (ardop_cplx){0, 0};
	near_wt = 0;
	for (int n = 0; n < count; n++) {
		int i = count - 1 - n;
		ardop_cplx *h = &s->h[i];
		const ardop_cplx u = s->u[i];
		float w = wsum[i] + near_wt + 1e-3f;

		h->re = (h->re + near.re) / w;
		h->im = (h->im + near.im) / w;
		near.re = (near.re + u.re) * PSK_MEMORY;
		near.im = (near.im + u.im) * PSK_MEMORY;
		near_wt = (near_wt + s->weight[i]) * PSK_MEMORY;

		float er = u.re - s->weight[i] * h->re;
		float ei = u.im - s->weight[i] * h->im;
		resid += er * er + ei * ei;
		resid_wt += 1;
	}
	return resid / resid_wt + 1.0f;
}

/* How likely each absolute phase (and ring) of symbol i is. */
static void psk_judge(struct psk *s, int i, float noise)
{
	const ardop_cplx h = s->h[i];
	const ardop_cplx y = s->y[i];
	float full[16] = {0};
	float prob[16];

	for (int k = 0; k < s->order; k++) {
		/* h rotated to phase k, projected on y */
		float hr = h.re * s->cs[k] - h.im * s->sn[k];
		float hi = h.re * s->sn[k] + h.im * s->cs[k];
		float dot = y.re * hr + y.im * hi;
		float pow_h = hr * hr + hi * hi;

		full[k] = (2 * dot - pow_h) / noise;
		if (s->qam)
			full[s->order + k] = (dot - 0.25f * pow_h) / noise;
	}
	to_probabilities(full, prob, s->qam ? 2 * s->order : s->order);

	ardop_cplx sent = {0, 0};
	float weight = 0;
	for (int k = 0; k < s->order; k++) {
		float a = prob[k];
		float b = s->qam ? prob[s->order + k] : 0;

		s->big[i][k] = a;
		s->small[i][k] = b;
		s->p[i][k] = a + b;
		sent.re += (a + 0.5f * b) * s->cs[k];
		sent.im += (a + 0.5f * b) * s->sn[k];
		weight += a + 0.25f * b;
	}
	s->u[i] = mul_conj(y, sent);
	s->weight[i] = weight;
}

/*
 * Once the data is mostly known, the leftover tuning error shows up as a slow
 * turn that can be measured over `lag` symbols, and so more finely. Undo it.
 */
static void psk_untwist(struct psk *s, int lag)
{
	float re = 0;
	float im = 0;

	for (int i = lag; i < s->count; i++) {
		ardop_cplx d = mul_conj(s->u[i], s->u[i - lag]);

		re += d.re;
		im += d.im;
	}
	float turn = atan2f(im, re) / (float)lag;
	for (int i = 0; i < s->count; i++) {
		s->y[i] = rotate(s->y[i], -turn * (float)i);
		s->u[i] = rotate(s->u[i], -turn * (float)i);
	}
}

/* The data is the step from one symbol to the next. */
static void psk_steps(const struct psk *s, float *llr)
{
	int levels = s->qam ? 2 : 1;

	for (int i = 1; i < s->count; i++) {
		float *out = &llr[(i - 1) * s->order * levels];

		for (int k = 0; k < s->order; k++) {
			float sa = 1e-12f;
			float sb = 1e-12f;

			for (int a = 0; a < s->order; a++) {
				int b = (a + k) % s->order;

				sa += s->p[i - 1][a] * s->big[i][b];
				sb += s->p[i - 1][a] * s->small[i][b];
			}
			out[k] += logf(sa);
			if (s->qam)
				out[s->order + k] += logf(sb);
		}
	}
}

void ardop_soft_psk(const ardop_cplx *z, int nsym, int order, bool qam,
		    float *llr)
{
	struct psk s;
	float step = TWO_PI / (float)order;

	if (nsym < 1 || nsym >= PSK_MAX_SYMBOLS || order < 2 || order > 8)
		return;
	s.count = nsym + 1;
	s.order = order;
	s.qam = qam;
	for (int k = 0; k < order; k++) {
		s.cs[k] = cosf(step * (float)k);
		s.sn[k] = sinf(step * (float)k);
	}

	psk_first_guess(&s, z);
	for (int pass = 0; pass < 4; pass++) {
		float noise = psk_path(&s);

		for (int i = 0; i < s.count; i++)
			psk_judge(&s, i, noise);
		if (pass < 2)
			psk_untwist(&s, pass == 0 ? 4 : 16);
	}
	psk_steps(&s, llr);
}

/* --- Reed-Solomon with the doubt kept --------------------------------------- */

enum {
	MAX_BLOCK = 255,
	MAX_FLIPS = 8,
	MAX_FLIP_PARITY = 16,
};

struct block {
	const ardop_rs *rs;
	int data_len;
	int rs_len;
	int total;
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

/* The symbols that were closest to a coin toss, least certain first. */
struct flips {
	int n;
	int sym[MAX_FLIPS];
	unsigned value[MAX_FLIPS];   /* what turns the best guess into the next */
	float margin[MAX_FLIPS];
};

static void keep_flip(struct flips *f, int sym, unsigned value, float margin)
{
	if (f->n == MAX_FLIPS && margin >= f->margin[MAX_FLIPS - 1])
		return;

	int at = f->n < MAX_FLIPS ? f->n++ : MAX_FLIPS - 1;

	while (at > 0 && f->margin[at - 1] > margin) {
		f->sym[at] = f->sym[at - 1];
		f->value[at] = f->value[at - 1];
		f->margin[at] = f->margin[at - 1];
		at--;
	}
	f->sym[at] = sym;
	f->value[at] = value;
	f->margin[at] = margin;
}

/* The likeliest and second likeliest of a symbol's values. */
static void best_two(const float *v, int size, int *best, int *next)
{
	*best = v[1] > v[0] ? 1 : 0;
	*next = 1 - *best;
	for (int k = 2; k < size; k++) {
		if (v[k] > v[*best]) {
			*next = *best;
			*best = k;
		} else if (v[k] > v[*next]) {
			*next = k;
		}
	}
}

/*
 * Take the best guess at every symbol, put the bytes in order of certainty and
 * pick out the symbols worth swapping.
 */
static void first_guess(struct block *b, uint8_t *hard, struct flips *f)
{
	float byte_margin[MAX_BLOCK];
	int nsym = b->total * 8 / b->bits;
	int size = 1 << b->bits;

	for (int i = 0; i < MAX_BLOCK; i++)
		byte_margin[i] = 1e9f;

	for (int s = 0; s < nsym; s++) {
		const float *v = &b->llr[s * size];
		int first = s * b->bits / 8;
		int last = (s * b->bits + b->bits - 1) / 8;
		int best;
		int next;

		best_two(v, size, &best, &next);
		float margin = v[best] - v[next];

		xor_symbol(hard, b->total, s, b->bits, (unsigned)best);
		for (int pos = first; pos <= last; pos++)
			if (margin < byte_margin[pos])
				byte_margin[pos] = margin;
		keep_flip(f, s, (unsigned)(best ^ next), margin);
	}

	for (int i = 0; i < b->total; i++) {
		int at = i;

		while (at > 0 && byte_margin[b->order[at - 1]] > byte_margin[i]) {
			b->order[at] = b->order[at - 1];
			at--;
		}
		b->order[at] = (uint8_t)i;
	}
}

/* Swap the least certain symbols for their second guess, in every combination. */
static bool try_flips(const struct block *b, const uint8_t *hard,
		      const struct flips *f)
{
	for (unsigned pattern = 1; pattern < (1u << f->n); pattern++) {
		uint8_t cand[MAX_BLOCK];

		memcpy(cand, hard, sizeof(cand));
		for (int i = 0; i < f->n; i++)
			if ((pattern >> i) & 1u)
				xor_symbol(cand, b->total, f->sym[i], b->bits,
					   f->value[i]);
		if (try_candidate(b, cand, 0))
			return true;
	}
	return false;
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
	struct flips flips = {0};

	if (data_len < 1 || rs_len < 1 || b.total > MAX_BLOCK || bits < 2
	    || bits > 4)
		return false;
	first_guess(&b, hard, &flips);

	/* Erasing as many bytes as there is parity would make anything fit. */
	for (int erase = 0; erase < rs_len; erase += 2)
		if (try_candidate(&b, hard, erase))
			return true;

	/* Swapping symbols helps where there is little parity. With more of it,
	 * erasing does the job, and trying swaps would only take time. */
	return rs_len <= MAX_FLIP_PARITY && try_flips(&b, hard, &flips);
}
