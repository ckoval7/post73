/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "modem/acquire.h"

#include <math.h>
#include <string.h>

#include "codec/frame.h"

static const float TWO_PI = 6.2831853f;

enum {
	TYPE_SYMBOLS = 10,
	LEAD_SYMBOLS = 10,     /* the sync symbol and nine of leader */
	SYMBOLS = TYPE_SYMBOLS + LEAD_SYMBOLS,
	BLOCK = 5,             /* symbols added up in phase: 100 ms */
	HOPS = ARDOP_ACQ_SYMBOL / ARDOP_ACQ_HOP,
	WAIT_SYMBOLS = 7,      /* keep looking this long for a better match */
	EARLIER_SYMBOLS = 6,
	FIRST_NOT_NAK = 0x20,
	TURNS = 5,             /* fine tuning steps, 2.5 Hz apart */
};

#define BIN_HZ 12.5f
#define FIRST_BIN_HZ 1325.0f
#define TURN_HZ 2.5f

/* Bin of the lowest tone (1425 Hz) with no tuning error, and bins per tone. */
#define TONE0_BIN 8
#define TONE_BINS 4

/* Total score a match needs. The four parts are each about 1 in noise alone,
 * so this is reached by chance less than once in 1e10 tries. */
#define ACQ_THRESHOLD 32.0f
/* And the part that comes from the frame type field. */
#define ACQ_TYPE_THRESHOLD 18.0f
/* Every part has to show some signal, or a steady carrier or a piece of the
 * leader could make up the total by itself. */
#define ACQ_BLOCK_MIN 4.0f
#define ACQ_LEAD_MIN 6.0f
/* The leader's share of the type field's score is one half when nothing
 * fades. */
#define ACQ_LEAD_SHARE 0.10f
/* How much stronger, in total, other tones may be than the ones the frame type
 * calls for. A strong frame of another session fails this. */
#define ACQ_MAX_CONFLICT 20.0f
/* The same for any one symbol: session ids can differ in just one. */
#define ACQ_SYMBOL_CONFLICT 10.0f

/* How far ahead of our session id another one may be. With 255 others to pick
 * from, noise alone puts one of them a little ahead of the right one. On
 * simulated paths this turns away about 1 in 200 of our own weak ACKs. */
#define ACQ_OTHER_SESSION_LEAD 6.0f

/* Energy across the whole search band that the match leaves unexplained, in
 * units of the noise, has to stay under MISFIT_BASE + MISFIT_SHARE * score.
 * Measured on simulated paths, right matches leave 100 +/- 20 and a little of
 * their own strength; pieces of leader or data lined up wrong leave much more
 * as soon as they are strong enough to match at all. */
#define MISFIT_BASE 126.0f
#define MISFIT_SHARE 0.12f

/* Phasors of the bins for the 240 samples starting at `start`. */
static void spectrum(const ardop_acquire *a, uint64_t start, ardop_cplx *out)
{
	for (int b = 0; b < ARDOP_ACQ_BINS; b++) {
		float w = TWO_PI * (FIRST_BIN_HZ + BIN_HZ * (float)b) / 12000;
		float coeff = 2 * cosf(w);
		float z1 = 0;
		float z2 = 0;

		for (int i = 0; i < ARDOP_ACQ_SYMBOL; i++) {
			float z = (float)a->history[(start + (uint64_t)i)
						    & (ARDOP_ACQ_HISTORY - 1)]
				  + coeff * z1 - z2;
			z2 = z1;
			z1 = z;
		}
		/* sum x[i] e^(-jwi), from the recursion's last two values */
		float re = z1 - z2 * cosf(w);
		float im = z2 * sinf(w);
		float turn = -w * (float)(ARDOP_ACQ_SYMBOL - 1);
		float c = cosf(turn);
		float s = sinf(turn);

		out[b] = (ardop_cplx){re * c - im * s, re * s + im * c};
	}
}

static float power(ardop_cplx v)
{
	return v.re * v.re + v.im * v.im;
}

/* Mean noise power in a bin, from the median, which a few tones don't move. */
static float row_noise(const ardop_cplx *row)
{
	float p[ARDOP_ACQ_BINS];

	for (int i = 0; i < ARDOP_ACQ_BINS; i++) {
		float v = power(row[i]);
		int at = i;

		while (at > 0 && p[at - 1] > v) {
			p[at] = p[at - 1];
			at--;
		}
		p[at] = v;
	}
	return p[ARDOP_ACQ_BINS / 2] / 0.693f;
}

/* The tone each frame type symbol should be on, 0 being 1425 Hz. */
static void type_tones(uint8_t type, uint8_t session, uint8_t *tones)
{
	uint8_t second = (uint8_t)(type ^ session);

	for (int k = 0; k < 4; k++) {
		tones[k] = (uint8_t)((type >> (6 - 2 * k)) & 3);
		tones[5 + k] = (uint8_t)((second >> (6 - 2 * k)) & 3);
	}
	tones[4] = ardop_frame_type_parity(type);
	tones[9] = tones[4];
}

/*
 * Frame types that mean the same to the link. ACKs differ only in the signal
 * quality they report, and so do NAKs, so taking one for its neighbour does no
 * harm. Any other mix-up does.
 */
static int meaning(uint8_t type)
{
	if (type >= ARDOP_FRAME_DATA_ACK_MIN)
		return ARDOP_FRAME_DATA_ACK_MIN;
	return type < FIRST_NOT_NAK ? 0 : type;
}

/* Everything known about one starting point. */
struct view {
	const ardop_cplx *row[SYMBOLS];   /* the 10 lead symbols, then type */
	float noise;
};

static ardop_cplx turned(ardop_cplx v, float ang, float sign)
{
	float c = sign * cosf(ang);
	float s = sign * sinf(ang);

	return (ardop_cplx){v.re * c - v.im * s, v.re * s + v.im * c};
}

/* The leader: 1475 and 1525 Hz, in opposite phase, scaled to one symbol. */
static ardop_cplx lead_symbol(const ardop_cplx *row, int shift)
{
	ardop_cplx lo = row[TONE0_BIN + shift + TONE_BINS];
	ardop_cplx hi = row[TONE0_BIN + shift + 2 * TONE_BINS];

	return (ardop_cplx){(lo.re - hi.re) * 0.7071f,
			    (lo.im - hi.im) * 0.7071f};
}

/*
 * Every symbol starts at the same phase apart from an alternating sign, which
 * the sync symbol breaks, and the tuning error.
 */
static float symbol_sign(int i)
{
	if (i == LEAD_SYMBOLS - 1)
		return 1;
	return (i & 1) ? -1.0f : 1.0f;
}

static float block_score(const ardop_cplx *v, float noise)
{
	ardop_cplx sum = {0, 0};

	for (int i = 0; i < BLOCK; i++) {
		sum.re += v[i].re;
		sum.im += v[i].im;
	}
	return power(sum) / (noise * BLOCK);
}

/* What a view holds at one tuning, against its noise. */
struct tuned {
	const struct view *v;
	float hz;
	float lead;                       /* how well the leader fits */
	float total;                      /* all the energy in the tones */
	float carrier;                    /* what a steady carrier would explain */
	float strongest[TYPE_SYMBOLS];    /* the strongest tone of each symbol */
	ardop_cplx tone[TYPE_SYMBOLS][4];
};

/* All the energy in bins that a tone of the signal could be in. */
static float tone_energy(const struct view *v, int shift)
{
	float total = 0;

	for (int i = 0; i < SYMBOLS; i++)
		for (int b = (TONE0_BIN + shift) % TONE_BINS; b < ARDOP_ACQ_BINS;
		     b += TONE_BINS)
			total += power(v->row[i][b]);
	return total / v->noise;
}

/* A steady carrier keeps all its energy in one bin. */
static float carrier_energy(const struct view *v)
{
	float carrier = 0;

	for (int b = 0; b < ARDOP_ACQ_BINS; b++) {
		float e = 0;

		for (int i = 0; i < SYMBOLS; i++)
			e += power(v->row[i][b]);
		carrier = e > carrier ? e : carrier;
	}
	return carrier / v->noise - SYMBOLS;
}

/* The strongest of the four tones in each frame type symbol. */
static void strongest_tones(const struct view *v, int shift, float *strongest)
{
	for (int i = 0; i < TYPE_SYMBOLS; i++) {
		const ardop_cplx *r = &v->row[LEAD_SYMBOLS + i][TONE0_BIN + shift];
		float top = 0;

		for (int t = 0; t < 4; t++) {
			float e = power(r[t * TONE_BINS]);

			top = e > top ? e : top;
		}
		strongest[i] = top;
	}
}

/* How well the leader fits, with `step` radians of tuning error a symbol. */
static float lead_score(const struct view *v, int shift, float step)
{
	ardop_cplx s[LEAD_SYMBOLS];

	for (int i = 0; i < LEAD_SYMBOLS; i++)
		s[i] = turned(lead_symbol(v->row[i], shift), step * (float)i,
			      symbol_sign(i));
	return block_score(&s[0], v->noise) + block_score(&s[BLOCK], v->noise);
}

/* The four tones of each frame type symbol, with the tuning error undone. */
static void type_phasors(const struct view *v, int shift, float step,
			 ardop_cplx tone[][4])
{
	for (int i = 0; i < TYPE_SYMBOLS; i++)
		for (int k = 0; k < 4; k++)
			tone[i][k] = turned(v->row[LEAD_SYMBOLS + i]
						  [TONE0_BIN + shift
						   + k * TONE_BINS],
					    step * (float)i,
					    symbol_sign(LEAD_SYMBOLS + i));
}

/* See whether one frame type fits better than the best so far. */
static void try_type(const struct tuned *u, uint8_t frame_type, uint8_t session,
		     ardop_acq_match *best, float *every)
{
	const float noise = u->v->noise;
	uint8_t tones[TYPE_SYMBOLS];
	ardop_cplx c[TYPE_SYMBOLS];
	float used = 0;
	float conflict = 0;
	float worst = 0;

	type_tones(frame_type, session, tones);
	for (int i = 0; i < TYPE_SYMBOLS; i++) {
		c[i] = u->tone[i][tones[i]];
		float e = power(c[i]);
		float lost = u->strongest[i] - e;

		used += e;
		conflict += lost;
		worst = lost > worst ? lost : worst;
	}
	float t1 = block_score(&c[0], noise);
	float t2 = block_score(&c[BLOCK], noise);
	float type = t1 + t2;
	float score = type + u->lead;

	if (every != NULL) {
		float *e = &every[meaning(frame_type)];

		*e = score > *e ? score : *e;
	}
	if (score <= best->score || type < ACQ_TYPE_THRESHOLD
	    || t1 < ACQ_BLOCK_MIN || t2 < ACQ_BLOCK_MIN
	    || u->lead < ACQ_LEAD_MIN || u->lead < ACQ_LEAD_SHARE * type
	    || u->total - score > MISFIT_BASE + MISFIT_SHARE * score
	    || score < u->carrier || worst > ACQ_SYMBOL_CONFLICT * noise
	    || conflict > ACQ_MAX_CONFLICT * noise)
		return;

	float per = used / TYPE_SYMBOLS / noise - 1;

	best->score = score;
	best->type = frame_type;
	best->offset_hz = u->hz;
	best->sn_db = 10 * log10f(per > 0.05f ? per : 0.05f) - 17;
}

/*
 * Best match at one starting point, or a score of 0. If `every` is given, the
 * best score of each meaning is kept there too, including matches that some
 * test turned down.
 */
static ardop_acq_match match_at(const struct view *v, const ardop_acq_query *q,
				float *every)
{
	ardop_acq_match best = {0};
	struct tuned u = {.v = v, .carrier = carrier_energy(v)};
	int lo = (int)ceilf((q->offset_hz - q->range_hz) / BIN_HZ - 0.5f);
	int hi = (int)floorf((q->offset_hz + q->range_hz) / BIN_HZ + 0.5f);

	lo = lo < -8 ? -8 : lo;
	hi = hi > 8 ? 8 : hi;
	for (int shift = lo; shift <= hi; shift++) {
		u.total = tone_energy(v, shift);
		strongest_tones(v, shift, u.strongest);

		for (int turn = 0; turn < TURNS; turn++) {
			u.hz = BIN_HZ * (float)shift
			       + TURN_HZ * (float)(turn - TURNS / 2);
			float step = -TWO_PI * u.hz * 0.02f;

			u.lead = lead_score(v, shift, step);
			if (u.lead < ACQ_LEAD_MIN && every == NULL)
				continue;   /* nearly always, in noise */

			type_phasors(v, shift, step, u.tone);
			for (int n = 0; n < q->n_types; n++)
				try_type(&u, q->types[n], q->session_id, &best,
					 every);
		}
	}
	return best;
}

/* Settle the timing and tuning of a match more finely than the search grid. */
static void refine(const ardop_acquire *a, const ardop_acq_query *q,
		   ardop_acq_match *m)
{
	ardop_cplx rows[SYMBOLS][ARDOP_ACQ_BINS];
	ardop_acq_query one = *q;

	one.types = &m->type;
	one.n_types = 1;
	one.offset_hz = m->offset_hz;
	one.range_hz = 0;
	for (int step = 20; step >= 5; step /= 2) {
		uint64_t centre = m->start;

		for (int side = -1; side <= 1; side += 2) {
			uint64_t at = centre + (uint64_t)(int64_t)(side * step);
			struct view v = {.noise = 0};
			uint8_t type = m->type;

			one.types = &type;
			for (int i = 0; i < SYMBOLS; i++) {
				spectrum(a, at - (uint64_t)((LEAD_SYMBOLS - i)
							    * ARDOP_ACQ_SYMBOL),
					 rows[i]);
				v.row[i] = rows[i];
				v.noise += row_noise(rows[i]) / SYMBOLS;
			}
			ardop_acq_match try = match_at(&v, &one, NULL);
			if (try.score > m->score) {
				try.start = at;
				*m = try;
			}
		}
	}

	/* The leftover tuning error is the turn over two symbols. */
	uint8_t tones[TYPE_SYMBOLS];
	ardop_cplx s[SYMBOLS];
	int shift = (int)lrintf(m->offset_hz / BIN_HZ);
	float re = 0;
	float im = 0;

	type_tones(m->type, q->session_id, tones);
	for (int i = 0; i < SYMBOLS; i++) {
		int t = i - LEAD_SYMBOLS;

		spectrum(a, m->start + (uint64_t)(int64_t)(t * ARDOP_ACQ_SYMBOL),
			 rows[i]);
		ardop_cplx raw = t < 0 ? lead_symbol(rows[i], shift)
				       : rows[i][TONE0_BIN + shift
						 + tones[t] * TONE_BINS];
		s[i] = turned(raw, -TWO_PI * m->offset_hz * 0.02f * (float)i,
			      symbol_sign(i));
	}
	for (int i = 2; i < SYMBOLS; i++) {
		re += s[i].re * s[i - 2].re + s[i].im * s[i - 2].im;
		im += s[i].im * s[i - 2].re - s[i].re * s[i - 2].im;
	}
	m->offset_hz += atan2f(im, re) / (TWO_PI * 0.02f * 2);
}

/*
 * How far the best frame type field with somebody else's session id is ahead of
 * the best one with ours. A weak frame of another session can come close enough
 * to one of ours to pass every other test, because those only ask how well ours
 * fits.
 */
static float other_session_lead(const ardop_acquire *a, const ardop_acq_query *q,
				const ardop_acq_match *m)
{
	ardop_cplx t[TYPE_SYMBOLS][4];
	int shift = (int)lrintf(m->offset_hz / BIN_HZ);
	float noise = 0;
	float ours = 0;
	float other = 0;

	for (int i = 0; i < TYPE_SYMBOLS; i++) {
		ardop_cplx row[ARDOP_ACQ_BINS];

		spectrum(a, m->start + (uint64_t)(i * ARDOP_ACQ_SYMBOL), row);
		noise += row_noise(row) / TYPE_SYMBOLS;
		for (int k = 0; k < 4; k++)
			t[i][k] = turned(row[TONE0_BIN + shift + k * TONE_BINS],
					 -TWO_PI * m->offset_hz * 0.02f
						 * (float)i,
					 symbol_sign(LEAD_SYMBOLS + i));
	}
	noise += 1.0f;
	for (int n = 0; n < q->n_types; n++)
		for (int id = 0; id < 256; id++) {
			uint8_t tones[TYPE_SYMBOLS];
			ardop_cplx c[TYPE_SYMBOLS];

			type_tones(q->types[n], (uint8_t)id, tones);
			for (int i = 0; i < TYPE_SYMBOLS; i++)
				c[i] = t[i][tones[i]];
			float score = block_score(&c[0], noise)
				      + block_score(&c[BLOCK], noise);
			float *best = id == q->session_id ? &ours : &other;

			*best = score > *best ? score : *best;
		}
	return other - ours;
}

/* The view of a type field starting at row `first`. */
static struct view view_of_rows(const ardop_acquire *a, uint64_t first)
{
	struct view v = {.noise = 1.0f};

	for (int i = 0; i < SYMBOLS; i++) {
		uint64_t at = (first - (uint64_t)(LEAD_SYMBOLS * HOPS)
			       + (uint64_t)(i * HOPS))
			      & (ARDOP_ACQ_ROWS - 1);

		v.row[i] = a->row[at];
		v.noise += a->row_noise[at] / SYMBOLS;
	}
	return v;
}

/*
 * How far a match is ahead of anything that means something else, there or a
 * few symbols to either side. A match that a test turned down still counts: when
 * a fade spoils the right one, a wrong one next to it can pass every test.
 */
static float margin_of(const ardop_acquire *a, const ardop_acq_query *q,
		       const ardop_acq_match *m)
{
	float every[256] = {0};
	float margin = m->score;
	uint64_t at = m->start / ARDOP_ACQ_HOP - EARLIER_SYMBOLS * HOPS;
	uint64_t end = a->rows_done - (TYPE_SYMBOLS - 1) * HOPS;

	for (; at < end; at += 2) {
		struct view v = view_of_rows(a, at);

		(void)match_at(&v, q, every);
	}
	for (int i = 0; i < 256; i++)
		if (i != meaning(m->type) && m->score - every[i] < margin)
			margin = m->score - every[i];
	return margin;
}

void ardop_acquire_feed(ardop_acquire *a, const int16_t *samples, int n)
{
	for (int i = 0; i < n; i++)
		a->history[(a->total + (uint64_t)i) & (ARDOP_ACQ_HISTORY - 1)] =
			samples[i];
	a->total += (uint64_t)n;
}

void ardop_acquire_skip(ardop_acquire *a)
{
	a->not_before = a->total;
	a->have_best = false;
}

bool ardop_acquire_search(ardop_acquire *a, const ardop_acq_query *q,
			  ardop_acq_match *out)
{
	/* After a gap, start again where there is still history. */
	const uint64_t reach =
		(uint64_t)(SYMBOLS + 1 + EARLIER_SYMBOLS) * HOPS;
	uint64_t want = a->total / ARDOP_ACQ_HOP;

	if (want > a->rows_done + ARDOP_ACQ_ROWS)
		a->rows_done = want - ARDOP_ACQ_ROWS;

	while (a->rows_done * ARDOP_ACQ_HOP + ARDOP_ACQ_SYMBOL <= a->total) {
		uint64_t r = a->rows_done++;
		ardop_cplx *row = a->row[r & (ARDOP_ACQ_ROWS - 1)];

		spectrum(a, r * ARDOP_ACQ_HOP, row);
		a->row_noise[r & (ARDOP_ACQ_ROWS - 1)] = row_noise(row);

		/* This row is the last symbol of a field starting here. */
		if (r < reach)
			continue;
		uint64_t first = r - (TYPE_SYMBOLS - 1) * HOPS;
		uint64_t start = first * ARDOP_ACQ_HOP;

		if (start < a->not_before)
			continue;
		struct view v = view_of_rows(a, first);
		ardop_acq_match m = match_at(&v, q, NULL);
		m.start = start;
		if (m.score > ACQ_THRESHOLD
		    && (!a->have_best || m.score > a->best.score)) {
			a->best = m;
			a->have_best = true;
		} else if (a->have_best
			   && start >= a->best.start
				       + ARDOP_ACQ_SYMBOL * WAIT_SYMBOLS) {
			float margin = margin_of(a, q, &a->best);
			refine(a, q, &a->best);
			a->best.margin = margin;
			a->have_best = false;
			a->not_before = a->best.start + ARDOP_ACQ_SYMBOL;
			if (other_session_lead(a, q, &a->best)
			    > ACQ_OTHER_SESSION_LEAD)
				continue;
			*out = a->best;
			return true;
		}
	}
	return false;
}
