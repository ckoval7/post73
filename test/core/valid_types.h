/* SPDX-FileCopyrightText: 2026 Ryan Barber and the ardopb contributors
 * SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#ifndef TEST_CORE_VALID_TYPES_H_
#define TEST_CORE_VALID_TYPES_H_

#include <stdint.h>

#include "codec/frame.h"

static const int kRSLens[] = {2, 4, 8, 16, 32, 36, 50, 64};
#define NUM_RSLENS ((int)(sizeof kRSLens / sizeof kRSLens[0]))

/* Candidate frame types for the receive-only frame-type decode: every byte the
 * core frame table names (the inherited bytValidFrameTypesALL set). */
static uint8_t g_valid_types[256];
static int g_valid_len;

static void build_valid_types(void)
{
	if (g_valid_len)
		return;
	for (int b = 0; b < 256; b++)
		if (ardop_frame_spec_for((uint8_t)b))
			g_valid_types[g_valid_len++] = (uint8_t)b;
}

#endif /* TEST_CORE_VALID_TYPES_H_ */
