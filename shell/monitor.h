/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#ifndef ARDOP_SHELL_MONITOR_H_
#define ARDOP_SHELL_MONITOR_H_

#include <stdint.h>

#include "shell/backend_ma.h"
#include "shell/platform.h"
#include "shell/runtime.h"

/**
 * @file monitor.h
 * @brief `ardopb --monitor`: what a sound device hears, and no modem.
 *
 * For use beside another modem, such as Mercury or Dire Wolf, that has the
 * radio. Its sound device is opened a second time, for recording only, and the
 * waterfall and the level go to the telemetry port. Nothing is decoded, played
 * or keyed.
 */

/**
 * @brief Serve @p port until asked to stop or the device is lost.
 *
 * @param rt   Initialised. Only its telemetry is used, so it receives nothing.
 * @param mb   Opened with ::ardop_ma_config::capture_only. Not closed.
 * @param ops  As ardop_backend_ma_open() filled it in.
 * @return The program's exit status.
 */
int ardop_monitor_run(uint16_t port, ardop_runtime *rt,
		      const ardop_ma_backend *mb,
		      const ardop_platform_ops *ops);

#endif /* ARDOP_SHELL_MONITOR_H_ */
