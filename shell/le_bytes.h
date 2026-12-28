/* SPDX-FileCopyrightText: 2026 Ryan Barber and the ardopb contributors
 * SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#ifndef ARDOP_SHELL_LE_BYTES_H_
#define ARDOP_SHELL_LE_BYTES_H_

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/**
 * @file le_bytes.h
 * @brief Little-endian scalars, one byte at a time, for the telemetry stream
 *        and the capture file.
 *
 * The writers advance the pointer they are given; the readers don't.
 */

/* --- little-endian scalar writers ---------------------------------------- */

static inline void put_u8(uint8_t **p, uint8_t v)
{
	*(*p)++ = v;
}

static inline void put_u16(uint8_t **p, uint16_t v)
{
	*(*p)++ = (uint8_t)(v & 0xFFu);
	*(*p)++ = (uint8_t)((v >> 8) & 0xFFu);
}

static inline void put_u32(uint8_t **p, uint32_t v)
{
	*(*p)++ = (uint8_t)(v & 0xFFu);
	*(*p)++ = (uint8_t)((v >> 8) & 0xFFu);
	*(*p)++ = (uint8_t)((v >> 16) & 0xFFu);
	*(*p)++ = (uint8_t)((v >> 24) & 0xFFu);
}

static inline void put_i16(uint8_t **p, int16_t v)
{
	put_u16(p, (uint16_t)v);
}

/* IEEE-754 single precision is what every platform this runs on uses; the copy
 * moves the bits without reinterpreting them as an integer value. */
static inline void put_f32(uint8_t **p, float v)
{
	uint32_t bits;
	memcpy(&bits, &v, sizeof(bits));
	put_u32(p, bits);
}

static inline void put_bytes(uint8_t **p, const uint8_t *src, size_t n)
{
	memcpy(*p, src, n);
	*p += n;
}

/* --- little-endian scalar readers ---------------------------------------- */

static inline uint16_t get_u16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t get_u32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
	       | ((uint32_t)p[3] << 24);
}

static inline int16_t get_i16(const uint8_t *p)
{
	return (int16_t)get_u16(p);
}

static inline float get_f32(const uint8_t *p)
{
	uint32_t bits = get_u32(p);
	float v;
	memcpy(&v, &bits, sizeof(v));
	return v;
}

#endif /* ARDOP_SHELL_LE_BYTES_H_ */
