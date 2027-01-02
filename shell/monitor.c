/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "shell/monitor.h"

#include <stdio.h>

#include "shell/loop.h"
#include "shell/sys.h"
#include "shell/telemetry_tcp.h"

/**
 * @file monitor.c
 * @brief Listening beside another modem (see monitor.h).
 */

int ardop_monitor_run(uint16_t port, ardop_runtime *rt,
		      const ardop_ma_backend *mb,
		      const ardop_platform_ops *ops)
{
	ardop_telemetry_tcp *tlm = ardop_telemetry_tcp_open(port);
	if (!tlm) {
		fprintf(stderr, "telemetry: failed to open port %u\n",
			(unsigned)port);
		return 1;
	}
	ardop_telemetry_tcp_attach(tlm, rt);

	static int16_t in[ARDOP_LOOP_BLOCK];
	while (!ardop_stop_requested()
	       && ardop_backend_ma_fault(mb) == ARDOP_FAULT_NONE) {
		ardop_telemetry_tcp_service(tlm, rt);
		size_t n = ops->read_audio(ops->ctx, in, ARDOP_LOOP_BLOCK);
		ardop_runtime_telemetry_audio(rt, in, n);
		ardop_runtime_telemetry_spectrum(rt, in, n);
	}

	ardop_fault f = ardop_backend_ma_fault(mb);
	if (f != ARDOP_FAULT_NONE)
		fprintf(stderr, "\nfault: %s\n", ardop_fault_str(f));
	ardop_telemetry_tcp_close(tlm);
	return f == ARDOP_FAULT_NONE ? 0 : 1;
}
