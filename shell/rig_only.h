/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#ifndef ARDOP_SHELL_RIG_ONLY_H_
#define ARDOP_SHELL_RIG_ONLY_H_

#include <stdint.h>

#include "shell/backend_tci.h"
#include "shell/ptt.h"

/**
 * @file rig_only.h
 * @brief `ardopb --rig-only`: the radio's tuning and keying, and no modem.
 *
 * For use beside another modem, such as Mercury, that has the radio's audio.
 * A host program tunes and keys through the `--rigctl` port, so every radio
 * ardopb can reach works with that modem too.
 */

/**
 * @brief The longest one transmission may be, after which the radio is unkeyed.
 *
 * Mercury's own limit is 30 s; this only catches a host that has hung.
 */
#define ARDOP_RIG_ONLY_MAX_KEY_MS 60000u

/**
 * @brief Serve @p rigctl_port until asked to stop or the radio is lost.
 *
 * Exactly one of @p ptt and @p tci is given. Neither is closed.
 *
 * @return The program's exit status.
 */
int ardop_rig_only_run(uint16_t rigctl_port, ardop_ptt *ptt,
		       ardop_tci_backend *tci);

#endif /* ARDOP_SHELL_RIG_ONLY_H_ */
