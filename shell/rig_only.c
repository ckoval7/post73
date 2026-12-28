/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "shell/rig_only.h"

#include <stdio.h>

#include "shell/rigctl_tcp.h"
#include "shell/sys.h"

/**
 * @file rig_only.c
 * @brief The radio without the modem (see rig_only.h).
 */

/* How long a keying command may wait to be noticed. */
#define POLL_MS 2

struct rig {
	ardop_ptt *ptt;
	ardop_tci_backend *tci;
	uint64_t keyed_at;
};

static ardop_fault fault(const struct rig *r)
{
	return r->tci ? ardop_backend_tci_fault(r->tci)
		      : ardop_ptt_fault(r->ptt);
}

static uint64_t get_freq(void *ctx)
{
	struct rig *r = ctx;
	return r->tci ? ardop_backend_tci_freq(r->tci)
		      : ardop_ptt_get_freq(r->ptt);
}

static bool set_freq(void *ctx, uint64_t hz)
{
	struct rig *r = ctx;
	return r->tci ? ardop_backend_tci_set_freq(r->tci, hz)
		      : ardop_ptt_set_freq(r->ptt, hz);
}

static bool get_ptt(void *ctx)
{
	struct rig *r = ctx;
	return r->tci ? ardop_backend_tci_keyed(r->tci)
		      : ardop_ptt_keyed(r->ptt);
}

static bool set_ptt(void *ctx, bool key)
{
	struct rig *r = ctx;
	if (key && !get_ptt(r))
		r->keyed_at = ardop_mono_ms();
	if (r->tci)
		ardop_backend_tci_key(r->tci, key);
	else
		ardop_ptt_set(r->ptt, key);
	return fault(r) == ARDOP_FAULT_NONE;
}

int ardop_rig_only_run(uint16_t rigctl_port, ardop_ptt *ptt,
		       ardop_tci_backend *tci)
{
	struct rig r = {.ptt = ptt, .tci = tci};
	const ardop_rigctl_ops ops = {
		.ctx = &r,
		.get_freq = get_freq,
		.set_freq = set_freq,
		.get_ptt = get_ptt,
		.set_ptt = set_ptt,
	};
	ardop_rigctl_tcp *srv = ardop_rigctl_tcp_open(rigctl_port, &ops);
	if (!srv) {
		fprintf(stderr, "rigctl: failed to open port %u\n",
			(unsigned)rigctl_port);
		return 1;
	}
	fprintf(stderr, "radio: ready on port %u\n", (unsigned)rigctl_port);

	while (!ardop_stop_requested() && fault(&r) == ARDOP_FAULT_NONE) {
		ardop_rigctl_tcp_service(srv);
		if (tci)
			ardop_backend_tci_poll(tci, POLL_MS);
		else
			ardop_sleep_ms(POLL_MS);
		if (get_ptt(&r)
		    && ardop_mono_ms() - r.keyed_at
			       > ARDOP_RIG_ONLY_MAX_KEY_MS) {
			fprintf(stderr, "radio: keyed for %u s, unkeying\n",
				ARDOP_RIG_ONLY_MAX_KEY_MS / 1000u);
			(void)set_ptt(&r, false);
		}
	}

	ardop_fault f = fault(&r);
	if (f != ARDOP_FAULT_NONE)
		fprintf(stderr, "\nfault: %s -- unkeying\n",
			ardop_fault_str(f));
	if (get_ptt(&r))
		(void)set_ptt(&r, false);
	ardop_rigctl_tcp_close(srv);
	return f == ARDOP_FAULT_NONE ? 0 : 1;
}
