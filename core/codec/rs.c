#include "codec/rs.h"

#include <stddef.h>

/*
 * Reed-Solomon over GF(2^8), transcribed from Simon Rockliff's 1991 reference
 * encoder/decoder as carried in the forked implementation. The algorithm is
 * unchanged and deliberately not "cleaned up" -- it is normative, and
 * test/core/test_rs.c pins every output to the original. What changed:
 *
 *   - the Galois-field tables (alpha_to, index_of), the generator polynomials
 *     (gg) and the length set moved from file-scope globals into the caller's
 *     ardop_rs, so encode and decode read only from a const context;
 *   - the diagnostic printf()s are gone; outcomes are the return values;
 *   - narrowing at the uint8_t boundary is spelled with explicit casts, and
 *     loop variables no longer shadow, to satisfy the strict core warnings.
 */

enum {
	NN = ARDOP_RS_SYMBOLS,  /* codeword length, 2^MM - 1 */
	MM = 8,                 /* symbol width in bits: GF(2^8) */
};

/* Generator polynomial table for a given parity length, or NULL if that length
 * was not one of those init'd. Read-only view into the const context. */
static const int *rs_gg(const ardop_rs *rs, int rslen)
{
	for (int i = 0; i < rs->rslen_count; i++)
		if (rs->rslen_set[i] == rslen)
			return rs->gg[i];
	return NULL;
}

/*
 * Build GF(2^8) from the primitive polynomial p(x) = x^8 + x^4 + x^3 + x^2 + 1
 * (the RFC5510 choice, 0x171). Fills the index<->polynomial lookup tables.
 */
static void generate_gf(ardop_rs *rs)
{
	const int pp[MM + 1] = {1, 0, 1, 1, 1, 0, 0, 0, 1};
	int mask = 1;

	rs->alpha_to[MM] = 0;
	for (int i = 0; i < MM; i++) {
		rs->alpha_to[i] = mask;
		rs->index_of[rs->alpha_to[i]] = i;
		if (pp[i] != 0)
			rs->alpha_to[MM] ^= mask;
		mask <<= 1;
	}
	rs->index_of[rs->alpha_to[MM]] = MM;
	mask >>= 1;
	for (int i = MM + 1; i < NN; i++) {
		if (rs->alpha_to[i - 1] >= mask)
			rs->alpha_to[i] = rs->alpha_to[MM]
				^ ((rs->alpha_to[i - 1] ^ mask) << 1);
		else
			rs->alpha_to[i] = rs->alpha_to[i - 1] << 1;
		rs->index_of[rs->alpha_to[i]] = i;
	}
	rs->index_of[0] = -1;
}

/*
 * Build the generator polynomial for each requested parity length as the
 * product of (X + alpha^i), i = 1..rslen, then store it in index form for
 * quicker encoding. The lengths must be distinct. Returns false if too many
 * lengths, or any length is too large, were requested.
 */
static bool gen_polys(ardop_rs *rs, const int *lengths, int count)
{
	if (count > ARDOP_RS_MAX_COUNT)
		return false;

	rs->rslen_count = count;
	for (int l = 0; l < count; l++) {
		if (lengths[l] > ARDOP_RS_MAX_RSLEN)
			return false;
		rs->rslen_set[l] = lengths[l];
	}

	for (int l = 0; l < rs->rslen_count; l++) {
		int rslen = rs->rslen_set[l];
		int *ggl = rs->gg[l];

		ggl[0] = 2;  /* primitive element alpha = 2 for GF(2^8) */
		ggl[1] = 1;  /* g(x) = (X + alpha) initially */
		for (int i = 2; i <= rslen; i++) {
			ggl[i] = 1;
			for (int j = i - 1; j > 0; j--) {
				if (ggl[j] != 0)
					ggl[j] = ggl[j - 1] ^ rs->alpha_to[
						(rs->index_of[ggl[j]] + i) % NN];
				else
					ggl[j] = ggl[j - 1];
			}
			/* gg[0] can never be zero */
			ggl[0] = rs->alpha_to[(rs->index_of[ggl[0]] + i) % NN];
		}
		for (int i = 0; i <= rslen; i++)
			ggl[i] = rs->index_of[ggl[i]];
	}
	return true;
}

/*
 * Systematic encode: take message symbols data[0..kk-1] in polynomial form and
 * produce rslen parity symbols bb[0..rslen-1], via the feedback shift register
 * defined by the generator polynomial. Caller guarantees rslen was init'd.
 */
static void encode_rs(const ardop_rs *rs, const int *data, int *bb, int rslen)
{
	const int *alpha_to = rs->alpha_to;
	const int *index_of = rs->index_of;
	const int *ggl = rs_gg(rs, rslen);
	int kk = NN - rslen;

	for (int i = 0; i < rslen; i++)
		bb[i] = 0;
	for (int i = kk - 1; i >= 0; i--) {
		int feedback = index_of[data[i] ^ bb[rslen - 1]];
		if (feedback != -1) {
			for (int j = rslen - 1; j > 0; j--) {
				if (ggl[j] != -1)
					bb[j] = bb[j - 1] ^ alpha_to[
						(ggl[j] + feedback) % NN];
				else
					bb[j] = bb[j - 1];
			}
			bb[0] = alpha_to[(ggl[0] + feedback) % NN];
		} else {
			for (int j = rslen - 1; j > 0; j--)
				bb[j] = bb[j - 1];
			bb[0] = 0;
		}
	}
}

/*
 * Berlekamp decode of a length-NN block rcvd[] supplied in index form. Computes
 * the syndromes, the error-location polynomial, its roots, and the error
 * values, correcting rcvd[] in place (returned in polynomial form). See rs.h
 * for the return-value contract; test_only stops after error detection.
 */
static int decode_rs(const ardop_rs *rs, int *rcvd, int rslen, bool test_only)
{
	const int *alpha_to = rs->alpha_to;
	const int *index_of = rs->index_of;

	int retval = 0;
	int i, j, u, q;
	int elp[ARDOP_RS_MAX_RSLEN + 2][ARDOP_RS_MAX_RSLEN];
	int d[ARDOP_RS_MAX_RSLEN + 2];
	int l[ARDOP_RS_MAX_RSLEN + 2];
	int u_lu[ARDOP_RS_MAX_RSLEN + 2];
	int s[ARDOP_RS_MAX_RSLEN + 1];
	int count = 0;
	int syn_error = 0;
	int root[ARDOP_RS_MAX_RSLEN / 2];
	int loc[ARDOP_RS_MAX_RSLEN / 2];
	int z[ARDOP_RS_MAX_RSLEN / 2 + 1];
	int err[NN];
	int reg[ARDOP_RS_MAX_RSLEN / 2 + 1];

	/* form the syndromes */
	for (i = 1; i <= rslen; i++) {
		s[i] = 0;
		for (j = 0; j < NN; j++)
			if (rcvd[j] != -1)
				s[i] ^= alpha_to[(rcvd[j] + i * j) % NN];
		if (s[i] != 0) {
			syn_error = 1;  /* non-zero syndrome => error */
			retval = 1;
			if (test_only)
				return retval;
		}
		s[i] = index_of[s[i]];  /* convert to index form */
	}
	if (test_only)
		return retval;

	if (!syn_error) {
		/* no non-zero syndromes: output received codeword unchanged */
		for (i = 0; i < NN; i++)
			rcvd[i] = (rcvd[i] != -1) ? alpha_to[rcvd[i]] : 0;
		return retval;
	}

	/* Berlekamp iteration for the error-location polynomial elp. */
	d[0] = 0;
	d[1] = s[1];
	elp[0][0] = 0;
	elp[1][0] = 1;
	for (i = 1; i < rslen; i++) {
		elp[0][i] = -1;
		elp[1][i] = 0;
	}
	l[0] = 0;
	l[1] = 0;
	u_lu[0] = -1;
	u_lu[1] = 0;
	u = 0;

	do {
		u++;
		if (d[u] == -1) {
			l[u + 1] = l[u];
			for (i = 0; i <= l[u]; i++) {
				elp[u + 1][i] = elp[u][i];
				elp[u][i] = index_of[elp[u][i]];
			}
		} else {
			/* find the word with the greatest u_lu[q] for which d[q] != 0 */
			q = u - 1;
			while ((d[q] == -1) && (q > 0))
				q--;
			if (q > 0) {
				j = q;
				do {
					j--;
					if ((d[j] != -1) && (u_lu[q] < u_lu[j]))
						q = j;
				} while (j > 0);
			}

			if (l[u] > l[q] + u - q)
				l[u + 1] = l[u];
			else
				l[u + 1] = l[q] + u - q;

			for (i = 0; i < rslen; i++)
				elp[u + 1][i] = 0;
			for (i = 0; i <= l[q]; i++)
				if (elp[q][i] != -1)
					elp[u + 1][i + u - q] = alpha_to[
						(d[u] + NN - d[q] + elp[q][i]) % NN];
			for (i = 0; i <= l[u]; i++) {
				elp[u + 1][i] ^= elp[u][i];
				elp[u][i] = index_of[elp[u][i]];
			}
		}
		u_lu[u + 1] = u - l[u + 1];

		/* form the (u+1)th discrepancy (none on the last iteration) */
		if (u < rslen) {
			if (s[u + 1] != -1)
				d[u + 1] = alpha_to[s[u + 1]];
			else
				d[u + 1] = 0;
			for (i = 1; i <= l[u + 1]; i++)
				if ((s[u + 1 - i] != -1) && (elp[u + 1][i] != 0))
					d[u + 1] ^= alpha_to[(s[u + 1 - i]
						+ index_of[elp[u + 1][i]]) % NN];
			d[u + 1] = index_of[d[u + 1]];
		}
	} while ((u < rslen) && (l[u + 1] <= rslen / 2));

	u++;
	if (l[u] > rslen / 2) {
		/* elp degree exceeds tt: cannot solve, output received as is */
		retval = -1;
		for (i = 0; i < NN; i++)
			rcvd[i] = (rcvd[i] != -1) ? alpha_to[rcvd[i]] : 0;
		return retval;
	}

	/* put elp into index form and find its roots by Chien search */
	for (i = 0; i <= l[u]; i++)
		elp[u][i] = index_of[elp[u][i]];
	for (i = 1; i <= l[u]; i++)
		reg[i] = elp[u][i];
	count = 0;
	for (i = 1; i <= NN; i++) {
		q = 1;
		for (j = 1; j <= l[u]; j++)
			if (reg[j] != -1) {
				reg[j] = (reg[j] + j) % NN;
				q ^= alpha_to[reg[j]];
			}
		if (!q) {  /* root found: store the error-location index */
			root[count] = i;
			loc[count] = NN - i;
			count++;
		}
	}

	if (count != l[u]) {
		/* root count != elp degree: more than tt errors, cannot solve */
		retval = -1;
		for (i = 0; i < NN; i++)
			rcvd[i] = (rcvd[i] != -1) ? alpha_to[rcvd[i]] : 0;
		return retval;
	}

	/* form the error-evaluator polynomial z(x) */
	for (i = 1; i <= l[u]; i++) {  /* z[0] = 1 always, not needed */
		if ((s[i] != -1) && (elp[u][i] != -1))
			z[i] = alpha_to[s[i]] ^ alpha_to[elp[u][i]];
		else if ((s[i] != -1) && (elp[u][i] == -1))
			z[i] = alpha_to[s[i]];
		else if ((s[i] == -1) && (elp[u][i] != -1))
			z[i] = alpha_to[elp[u][i]];
		else
			z[i] = 0;
		for (j = 1; j < i; j++)
			if ((s[j] != -1) && (elp[u][i - j] != -1))
				z[i] ^= alpha_to[(elp[u][i - j] + s[j]) % NN];
		z[i] = index_of[z[i]];
	}

	/* convert rcvd[] to polynomial form so errors can be applied */
	for (i = 0; i < NN; i++) {
		err[i] = 0;
		rcvd[i] = (rcvd[i] != -1) ? alpha_to[rcvd[i]] : 0;
	}

	/* evaluate and apply the error at each located position */
	for (i = 0; i < l[u]; i++) {
		err[loc[i]] = 1;  /* accounts for z[0] */
		for (j = 1; j <= l[u]; j++)
			if (z[j] != -1)
				err[loc[i]] ^= alpha_to[(z[j] + j * root[i]) % NN];
		if (err[loc[i]] != 0) {
			err[loc[i]] = index_of[err[loc[i]]];
			q = 0;  /* denominator of the error term */
			for (j = 0; j < l[u]; j++)
				if (j != i)
					q += index_of[1 ^ alpha_to[
						(loc[j] + root[i]) % NN]];
			q = q % NN;
			err[loc[i]] = alpha_to[(err[loc[i]] - q + NN) % NN];
			rcvd[loc[i]] ^= err[loc[i]];
		}
	}
	return retval;
}

bool ardop_rs_init(ardop_rs *rs, const int *rslens, int count)
{
	generate_gf(rs);
	return gen_polys(rs, rslens, count);
}

int ardop_rs_append(const ardop_rs *rs, uint8_t *data, int datalen, int rslen)
{
	int bb[ARDOP_RS_MAX_RSLEN];
	int padded[NN];

	if (rs->rslen_count == 0)
		return -1;
	if (rs_gg(rs, rslen) == NULL)
		return -1;
	if (datalen + rslen > NN)
		return -1;

	for (int i = 0; i < NN; i++)
		padded[i] = 0;
	for (int i = 0; i < datalen; i++)
		padded[i + NN - rslen - datalen] = data[i];

	encode_rs(rs, padded, bb, rslen);

	for (int i = 0; i < rslen; i++)
		data[datalen + i] = (uint8_t)bb[i];
	return 0;
}

int ardop_rs_correct(const ardop_rs *rs, uint8_t *data, int combinedlen,
		     int rslen, bool test_only)
{
	int padded[NN];
	int corrcount = 0;
	int retval;

	if (rs->rslen_count == 0)
		return -2;
	if (rs_gg(rs, rslen) == NULL)
		return -2;
	if (combinedlen > NN)
		return -2;

	for (int i = 0; i < NN; i++)
		padded[i] = 0;
	for (int i = 0; i < combinedlen; i++)
		padded[i + NN - combinedlen] = data[i];
	for (int i = 0; i < NN; i++)
		padded[i] = rs->index_of[padded[i]];  /* to index form */

	retval = decode_rs(rs, padded, rslen, test_only);
	if (retval == 0)
		return 0;  /* no errors: data untouched */
	if (test_only)
		return retval;
	if (retval == -1)
		return -1;  /* unrecoverable */

	/* errors detected and possibly corrected: copy back the differences */
	for (int i = 0; i < combinedlen; i++) {
		if (padded[i + NN - combinedlen] != data[i]) {
			corrcount++;
			data[i] = (uint8_t)padded[i + NN - combinedlen];
		}
	}

	/*
	 * Non-zero values in what should be zero padding mean invalid
	 * corrections were made -- the "corrected" data is probably wrong.
	 * Rejecting these cuts false positives sharply for small rslen. See the
	 * original's notes for the measured rates.
	 */
	if (retval == 1) {
		for (int i = 0; i < NN - combinedlen; i++)
			if (padded[i] != 0)
				return -1;
	}
	return corrcount;
}

/* Product of two field elements in polynomial form. */
static int gf_mul(const ardop_rs *rs, int a, int b)
{
	if (a == 0 || b == 0)
		return 0;
	return rs->alpha_to[(rs->index_of[a] + rs->index_of[b]) % NN];
}

/* poly(x) at x = alpha^e, for a polynomial of the given degree. */
static int gf_eval(const ardop_rs *rs, const int *poly, int degree, int e)
{
	int x = rs->alpha_to[e % NN];
	int v = 0;

	for (int i = degree; i >= 0; i--)
		v = gf_mul(rs, v, x) ^ poly[i];
	return v;
}

/*
 * The syndromes of a block whose last byte is `pad` places from the end of the
 * full codeword. Returns true if any is not zero, so there is something to fix.
 */
static bool syndromes(const ardop_rs *rs, const uint8_t *data, int combinedlen,
		      int rslen, int *synd)
{
	const int pad = NN - combinedlen;
	bool any = false;

	for (int i = 0; i < rslen; i++) {
		synd[i] = 0;
		for (int j = 0; j < combinedlen; j++)
			if (data[j] != 0)
				synd[i] ^= rs->alpha_to[
					(rs->index_of[data[j]]
					 + (i + 1) * (j + pad)) % NN];
		any = any || synd[i] != 0;
	}
	return any;
}

/*
 * Berlekamp-Massey. lambda comes in as the erasure locator and goes out as the
 * locator of the erasures and errors together. Returns its degree.
 */
static int find_locator(const ardop_rs *rs, const int *synd, int rslen,
			int n_erased, int *lambda)
{
	int prev[ARDOP_RS_MAX_RSLEN + 1];
	int degree = n_erased;

	for (int i = 0; i <= rslen; i++)
		prev[i] = lambda[i];
	for (int r = n_erased; r < rslen; r++) {
		int delta = 0;

		for (int i = 0; i <= degree && i <= r; i++)
			delta ^= gf_mul(rs, lambda[i], synd[r - i]);
		for (int i = rslen; i > 0; i--)   /* prev *= x */
			prev[i] = prev[i - 1];
		prev[0] = 0;
		if (delta == 0)
			continue;

		int inv = rs->alpha_to[(NN - rs->index_of[delta]) % NN];
		bool grow = 2 * degree <= r + n_erased;

		for (int i = 0; i <= rslen; i++) {
			int old = lambda[i];

			lambda[i] ^= gf_mul(rs, delta, prev[i]);
			if (grow)
				prev[i] = gf_mul(rs, old, inv);
		}
		if (grow)
			degree = r + 1 + n_erased - degree;
	}
	return degree;
}

/*
 * Forney's formula with first root alpha^1: omega / lambda' at alpha^e is what
 * to add to the byte there. Returns -1 if there is no answer.
 */
static int error_value(const ardop_rs *rs, const int *lambda, int degree,
		       const int *omega, int rslen, int e)
{
	int deriv = 0;

	for (int j = 1; j <= degree; j += 2)
		deriv ^= gf_mul(rs, lambda[j], rs->alpha_to[(j - 1) * e % NN]);
	if (deriv == 0)
		return -1;
	return gf_mul(rs, gf_eval(rs, omega, rslen - 1, e),
		      rs->alpha_to[(NN - rs->index_of[deriv]) % NN]);
}

/*
 * Errors-and-erasures decoding: Berlekamp-Massey started from the erasure
 * locator, then a Chien search and Forney's formula. Separate from decode_rs()
 * because that one is a faithful copy of the reference and stays that way.
 */
int ardop_rs_correct_erasures(const ardop_rs *rs, uint8_t *data,
			      int combinedlen, int rslen,
			      const uint8_t *erased, int n_erased)
{
	int synd[ARDOP_RS_MAX_RSLEN];
	int lambda[ARDOP_RS_MAX_RSLEN + 1] = {1};
	int omega[ARDOP_RS_MAX_RSLEN] = {0};
	uint8_t fixed[NN];

	if (rs_gg(rs, rslen) == NULL || combinedlen > NN || n_erased > rslen
	    || n_erased < 0)
		return -2;

	/* data[i] is the coefficient of x^(combinedlen - 1 - i) counted from
	 * the far end of the padded codeword, i.e. power i + pad. */
	const int pad = NN - combinedlen;

	if (!syndromes(rs, data, combinedlen, rslen, synd))
		return 0;

	for (int k = 0; k < n_erased; k++) {
		int x = rs->alpha_to[(erased[k] + pad) % NN];

		for (int i = k + 1; i > 0; i--)
			lambda[i] ^= gf_mul(rs, lambda[i - 1], x);
	}

	int degree = find_locator(rs, synd, rslen, n_erased, lambda);
	if (2 * degree > rslen + n_erased)
		return -1;
	for (int i = 0; i < rslen; i++)
		for (int j = 0; j <= i && j <= degree; j++)
			omega[i] ^= gf_mul(rs, lambda[j], synd[i - j]);

	int roots = 0;
	int changed = 0;
	for (int i = 0; i < combinedlen; i++) {
		int e = NN - (i + pad) % NN;   /* the inverse locator */

		fixed[i] = data[i];
		if (gf_eval(rs, lambda, degree, e) != 0)
			continue;
		roots++;

		int fix = error_value(rs, lambda, degree, omega, rslen, e);
		if (fix < 0)
			return -1;
		if (fix != 0) {
			fixed[i] = (uint8_t)(data[i] ^ fix);
			changed++;
		}
	}
	/* A root in the zero padding, or a missing one: not a real answer. */
	if (roots != degree)
		return -1;
	for (int i = 0; i < combinedlen; i++)
		data[i] = fixed[i];
	return changed;
}
