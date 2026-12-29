/* SPDX-License-Identifier: MIT */
#include "link/bandwidth.h"

#include <stdbool.h>

#include "codec/frame.h"

/**
 * @file bandwidth.c
 * @brief ARQ bandwidth negotiation, as IRSNegotiateBW (ARQ.c) does it.
 *
 * A station asks for at most some width, or for exactly one. We are set the same
 * way. The width we settle on suits both, and is the widest that does.
 */

/* The width a station asks for or is set to, and whether it takes no other. */
struct width {
	int hz;   /* 0 for none. */
	bool forced;
};

static struct width width_of_setting(ardop_arq_bandwidth setting)
{
	switch (setting) {
	case ARDOP_ARQ_BW_200_MAX:     return (struct width){200, false};
	case ARDOP_ARQ_BW_500_MAX:     return (struct width){500, false};
	case ARDOP_ARQ_BW_1000_MAX:    return (struct width){1000, false};
	case ARDOP_ARQ_BW_2000_MAX:    return (struct width){2000, false};
	case ARDOP_ARQ_BW_200_FORCED:  return (struct width){200, true};
	case ARDOP_ARQ_BW_500_FORCED:  return (struct width){500, true};
	case ARDOP_ARQ_BW_1000_FORCED: return (struct width){1000, true};
	case ARDOP_ARQ_BW_2000_FORCED: return (struct width){2000, true};
	case ARDOP_ARQ_BW_UNDEFINED:   break;
	}
	return (struct width){0, false};
}

static struct width width_of_request(uint8_t con_req_type)
{
	switch (con_req_type) {
	case ARDOP_FT_CON_REQ_200M:  return (struct width){200, false};
	case ARDOP_FT_CON_REQ_500M:  return (struct width){500, false};
	case ARDOP_FT_CON_REQ_1000M: return (struct width){1000, false};
	case ARDOP_FT_CON_REQ_2000M: return (struct width){2000, false};
	case ARDOP_FT_CON_REQ_200F:  return (struct width){200, true};
	case ARDOP_FT_CON_REQ_500F:  return (struct width){500, true};
	case ARDOP_FT_CON_REQ_1000F: return (struct width){1000, true};
	case ARDOP_FT_CON_REQ_2000F: return (struct width){2000, true};
	default:                     return (struct width){0, false};
	}
}

uint8_t ardop_negotiate_bandwidth(ardop_arq_bandwidth local,
				  uint8_t con_req_type, int *session_hz)
{
	struct width ours = width_of_setting(local);
	struct width theirs = width_of_request(con_req_type);
	int hz = ours.hz < theirs.hz ? ours.hz : theirs.hz;

	if ((ours.forced && hz != ours.hz) || (theirs.forced && hz != theirs.hz))
		return ARDOP_FT_CON_REJ_BW;

	uint8_t ack;
	switch (hz) {
	case 200:  ack = ARDOP_FT_CON_ACK_200; break;
	case 500:  ack = ARDOP_FT_CON_ACK_500; break;
	case 1000: ack = ARDOP_FT_CON_ACK_1000; break;
	case 2000: ack = ARDOP_FT_CON_ACK_2000; break;
	default:   return ARDOP_FT_CON_REJ_BW;
	}
	*session_hz = hz;
	return ack;
}

uint8_t ardop_bandwidth_conreq_type(ardop_arq_bandwidth setting)
{
	switch (setting) {
	case ARDOP_ARQ_BW_200_MAX:    return ARDOP_FT_CON_REQ_200M;
	case ARDOP_ARQ_BW_500_MAX:    return ARDOP_FT_CON_REQ_500M;
	case ARDOP_ARQ_BW_1000_MAX:   return ARDOP_FT_CON_REQ_1000M;
	case ARDOP_ARQ_BW_2000_MAX:   return ARDOP_FT_CON_REQ_2000M;
	case ARDOP_ARQ_BW_200_FORCED: return ARDOP_FT_CON_REQ_200F;
	case ARDOP_ARQ_BW_500_FORCED: return ARDOP_FT_CON_REQ_500F;
	case ARDOP_ARQ_BW_1000_FORCED:return ARDOP_FT_CON_REQ_1000F;
	case ARDOP_ARQ_BW_2000_FORCED:return ARDOP_FT_CON_REQ_2000F;
	case ARDOP_ARQ_BW_UNDEFINED:  break;
	}
	return 0;
}
