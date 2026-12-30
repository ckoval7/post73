/* SPDX-License-Identifier: MIT */
#include "shell/build.h"
#include "shell/host.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "codec/frame.h"
#include "codec/locator.h"
#include "codec/stationid.h"
#include "link/link.h"

/**
 * @file host.c
 * @brief The host command protocol (see host.h). Ported command-by-command from
 *        HostInterface.c's ProcessCommandFromHost, preserving reply strings.
 */

/* The ARQ bandwidth names, in ardop_arq_bandwidth order (index == enum value).
 * Ported verbatim from ARQ.c's ARQBandwidths so the wire strings match. */
static const char *const kBandwidths[] = {
	"200FORCED", "500FORCED", "1000FORCED", "2000FORCED",
	"200MAX",    "500MAX",    "1000MAX",    "2000MAX",    "UNDEFINED",
};
#define NUM_BANDWIDTHS ((int)(sizeof kBandwidths / sizeof kBandwidths[0]))

const char *ardop_host_bandwidth_name(ardop_arq_bandwidth bw)
{
	if ((int)bw < 0 || (int)bw >= NUM_BANDWIDTHS)
		return NULL;
	return kBandwidths[bw];
}

bool ardop_host_bandwidth_for_name(const char *name, ardop_arq_bandwidth *out)
{
	if (!name)
		return false;
	for (int i = 0; i < NUM_BANDWIDTHS; i++)
		if (strcmp(name, kBandwidths[i]) == 0) {
			if (out)
				*out = (ardop_arq_bandwidth)i;
			return true;
		}
	return false;
}

/* The protocol mode names. Three of them, so a switch rather than a table --
 * and the switch is what makes the compiler complain if a mode is ever added. */
const char *ardop_host_mode_name(ardop_link_mode mode)
{
	switch (mode) {
	case ARDOP_MODE_ARQ: return "ARQ";
	case ARDOP_MODE_FEC: return "FEC";
	case ARDOP_MODE_RXO: return "RXO";
	}
	return NULL;
}

bool ardop_host_mode_for_name(const char *name, ardop_link_mode *out)
{
	static const ardop_link_mode kAll[] = {ARDOP_MODE_ARQ, ARDOP_MODE_FEC,
					       ARDOP_MODE_RXO};
	if (!name)
		return false;
	for (size_t i = 0; i < sizeof kAll / sizeof kAll[0]; i++)
		if (strcmp(name, ardop_host_mode_name(kAll[i])) == 0) {
			if (out)
				*out = kAll[i];
			return true;
		}
	return false;
}

/* The host-facing protocol state names, from ARDOPC.c's ARDOPStates. */
const char *ardop_host_state_name(ardop_link_state state)
{
	switch (state) {
	case ARDOP_LINK_DISC:        return "DISC";
	case ARDOP_LINK_ISS_CON_REQ:
	case ARDOP_LINK_ISS_CON_ACK:
	case ARDOP_LINK_ISS:         return "ISS";
	case ARDOP_LINK_IRS_CON_ACK:
	case ARDOP_LINK_IRS_DATA:
	case ARDOP_LINK_IRS_FROM_ISS:return "IRS";
	case ARDOP_LINK_IDLE:        return "IDLE";
	case ARDOP_LINK_IRS_TO_ISS:  return "IRStoISS";
	case ARDOP_LINK_FEC_SEND:    return "FECSEND";
	}
	return "DISC";
}

static const char *host_state_name(const ardop_runtime *rt)
{
	return ardop_host_state_name(rt->link.state);
}

/* Whether the current state is a live connection DISCONNECT can act on
 * (IDLE/ISS/IRS/IRStoISS), matching the inherited DISCONNECT guard. */
static bool state_is_connected(const ardop_runtime *rt)
{
	const char *s = host_state_name(rt);
	return strcmp(s, "DISC") != 0 && strcmp(s, "FECSEND") != 0;
}

/* One command from the host, taken apart. */
struct request {
	ardop_runtime *rt;
	ardop_link *l;
	uint64_t now;
	const char *orig;   /* The whole line as it was sent. */
	const char *kw;     /* The command, in capitals. */
	char *params;       /* What follows it, in capitals. NULL for nothing. */
	char *reply;
	size_t cap;
};

/* printf into the reply buffer. A macro so that the compiler checks the format. */
#define replyf(q, ...) ((void)snprintf((q)->reply, (q)->cap, __VA_ARGS__))

static void reply_syntax_err(const struct request *q)
{
	replyf(q, "FAULT Syntax Err: %s %s", q->kw, q->params);
}

/* A boolean TRUE/FALSE command: query echoes state, set validates and applies.
 * Mirrors DoTrueFalseCmd, including its reply strings. */
static void do_bool(const struct request *q, bool *value)
{
	if (q->params == NULL) {
		replyf(q, "%s %s", q->kw, *value ? "TRUE" : "FALSE");
		return;
	}
	if (strcmp(q->params, "TRUE") == 0)
		*value = true;
	else if (strcmp(q->params, "FALSE") == 0)
		*value = false;
	else {
		reply_syntax_err(q);
		return;
	}
	replyf(q, "%s now %s", q->kw, *value ? "TRUE" : "FALSE");
}

/* A whole number from min to max. True if it was set. */
static bool do_number(const struct request *q, int *value, long min, long max)
{
	if (q->params == NULL) {
		replyf(q, "%s %d", q->kw, *value);
		return false;
	}
	char *end = NULL;
	long v = strtol(q->params, &end, 10);
	if (end == q->params || *end != '\0' || v < min || v > max) {
		reply_syntax_err(q);
		return false;
	}
	*value = (int)v;
	replyf(q, "%s now %ld", q->kw, v);
	return true;
}

/* Feed one host action command through the runtime. */
static void inject(const struct request *q, const ardop_host_cmd *cmd)
{
	ardop_runtime_host(q->rt, cmd, q->now);
}

static bool mycall_is_set(const struct request *q)
{
	if (q->l->mycall.str[0] != '\0')
		return true;
	replyf(q, "FAULT MYCALL not set");
	return false;
}

/* --- actions ------------------------------------------------------------- */

static void cmd_abort(const struct request *q)
{
	const ardop_host_cmd c = {.kind = ARDOP_CMD_ABORT};
	inject(q, &c);
	replyf(q, "ABORT");   /* To DD as well. */
}

static void cmd_arqcall(const struct request *q)
{
	const ardop_link *l = q->l;

	if (q->params == NULL) {
		replyf(q, "FAULT Syntax Err: ARQCALL: expected \"TARGET NATTEMPTS\"");
		return;
	}
	char *sp = strchr(q->params, ' ');
	long attempts = 0;   /* 0: the link's default. */
	if (sp) {
		*sp++ = '\0';
		char *end = NULL;
		attempts = strtol(sp, &end, 10);
		if (end == sp || *end != '\0' || attempts < 1
		    || attempts > 10000) {
			replyf(q, "FAULT Syntax Err: ARQCALL "
			       "%s %s: NATTEMPTS not valid", q->params, sp);
			return;
		}
	}
	ardop_stationid target;
	ardop_stationid_err e = ardop_stationid_from_str(q->params, &target);
	if (e) {
		replyf(q, "FAULT Syntax Err: ARQCALL %s: %s",
		       q->params, ardop_stationid_strerror(e));
		return;
	}
	if (!mycall_is_set(q))
		return;
	if (l->mode != ARDOP_MODE_ARQ) {
		replyf(q, "FAULT Not from mode %s",
		       l->mode == ARDOP_MODE_FEC ? "FEC" : "RXO");
		return;
	}
	const ardop_host_cmd c = {.kind = ARDOP_CMD_CONNECT, .target = target,
				  .bandwidth = ARDOP_ARQ_BW_UNDEFINED,
				  .arg = (int)attempts};
	inject(q, &c);
	replyf(q, "%s", q->orig);   /* echo the original command. */
}

static void cmd_disconnect(const struct request *q)
{
	if (!state_is_connected(q->rt)) {
		replyf(q, "DISCONNECT IGNORED");
		return;
	}
	const ardop_host_cmd c = {.kind = ARDOP_CMD_DISCONNECT};
	inject(q, &c);
	replyf(q, "DISCONNECT NOW TRUE");
}

static void cmd_break(const struct request *q)
{
	const ardop_host_cmd c = {.kind = ARDOP_CMD_BREAK};
	inject(q, &c);
	/* no reply, as in the original. */
}

static void cmd_sendid(const struct request *q)
{
	if (!mycall_is_set(q))
		return;
	if (q->l->state != ARDOP_LINK_DISC) {
		replyf(q, "FAULT Not from State %s", host_state_name(q->rt));
		return;
	}
	const ardop_host_cmd c = {.kind = ARDOP_CMD_SEND_ID};
	inject(q, &c);
	replyf(q, "SENDID");
}

static void cmd_fecsend(const struct request *q)
{
	const ardop_link *l = q->l;

	if (q->params == NULL) {
		replyf(q, "FAULT Syntax Err: FECSEND");
		return;
	}
	if (strcmp(q->params, "TRUE") != 0) {
		replyf(q, "FECSEND now FALSE");
		return;
	}
	if (!mycall_is_set(q))
		return;
	if (l->tx_len == 0 || !ardop_frame_is_data(l->fec_frame_type)) {
		replyf(q, "FAULT StartFEC failed for FECSEND TRUE.");
		return;
	}
	const ardop_host_cmd c = {.kind = ARDOP_CMD_FEC_SEND,
				  .arg = l->fec_frame_type};
	inject(q, &c);
	replyf(q, "FECSEND now TRUE");
}

/* --- configuration ------------------------------------------------------- */

static void cmd_mycall(const struct request *q)
{
	if (q->params == NULL) {
		replyf(q, "MYCALL %s", q->l->mycall.str);
		return;
	}
	ardop_stationid id;
	ardop_stationid_err e = ardop_stationid_from_str(q->params, &id);
	if (e) {
		replyf(q, "FAULT Syntax Err: MYCALL %s: %s",
		       q->params, ardop_stationid_strerror(e));
		return;
	}
	q->l->mycall = id;
	replyf(q, "MYCALL now %s", q->l->mycall.str);
}

static void cmd_gridsquare(const struct request *q)
{
	if (q->params == NULL) {
		replyf(q, "GRIDSQUARE %s", q->l->grid.grid);
		return;
	}
	ardop_locator loc;
	ardop_locator_err e = ardop_locator_from_str(q->params, &loc);
	if (e) {
		replyf(q, "FAULT Syntax Err: GRIDSQUARE %s: %s",
		       q->params, ardop_locator_strerror(e));
		return;
	}
	q->l->grid = loc;
	replyf(q, "GRIDSQUARE now %s", q->l->grid.grid);
}

/* "MYAUX N0AAA,N0BBB", with the given start. */
static void reply_auxcalls(const struct request *q, const char *start)
{
	const ardop_link *l = q->l;
	int off = snprintf(q->reply, q->cap, "%s", start);
	for (size_t i = 0; i < l->n_aux && off > 0 && (size_t)off < q->cap; i++)
		off += snprintf(q->reply + off, q->cap - (size_t)off, "%s%s",
				i == 0 ? " " : ",", l->auxcalls[i].str);
}

static void cmd_myaux(const struct request *q)
{
	if (q->params == NULL) {
		reply_auxcalls(q, "MYAUX");
		return;
	}
	size_t count = 0;
	ardop_stationid_err e = ardop_stationid_from_str_to_array(
		q->params, q->l->auxcalls, ARDOP_LINK_MAX_AUX, &count);
	if (e) {
		q->l->n_aux = 0;
		replyf(q, "FAULT Syntax Err: at callsign %zu: %s",
		       count, ardop_stationid_strerror(e));
		return;
	}
	q->l->n_aux = count;
	reply_auxcalls(q, "MYAUX now");
}

static void cmd_arqbw(const struct request *q)
{
	if (q->params == NULL) {
		replyf(q, "ARQBW %s", kBandwidths[q->l->bw_setting]);
		return;
	}
	ardop_arq_bandwidth bw;
	if (!ardop_host_bandwidth_for_name(q->params, &bw)) {
		reply_syntax_err(q);
		return;
	}
	q->l->bw_setting = bw;
	replyf(q, "ARQBW now %s", ardop_host_bandwidth_name(bw));
}

static void cmd_protocolmode(const struct request *q)
{
	if (q->params == NULL) {
		replyf(q, "PROTOCOLMODE %s", ardop_host_mode_name(q->l->mode));
		return;
	}
	ardop_link_mode m;
	if (!ardop_host_mode_for_name(q->params, &m)) {
		reply_syntax_err(q);
		return;
	}
	const ardop_host_cmd c = {.kind = ARDOP_CMD_SET_MODE, .arg = (int)m};
	inject(q, &c);
	replyf(q, "PROTOCOLMODE now %s", q->params);
}

static void cmd_fecmode(const struct request *q)
{
	if (q->params == NULL) {
		char name[32];
		bool known = ardop_data_frame_name(q->l->fec_frame_type, name,
						   sizeof(name));
		replyf(q, "FECMODE %s", known ? name : "UNKNOWN");
		return;
	}
	uint8_t ft;
	if (!ardop_data_frame_type_for_name(q->params, &ft)) {
		reply_syntax_err(q);
		return;
	}
	q->l->fec_frame_type = ft;
	replyf(q, "FECMODE now %s", q->params);
}

static void cmd_fecrepeats(const struct request *q)
{
	if (q->params == NULL) {
		replyf(q, "FECREPEATS %d", q->l->fec_repeats);
		return;
	}
	int v = atoi(q->params);
	if (v < 0 || v > 5) {
		reply_syntax_err(q);
		return;
	}
	q->l->fec_repeats = v;
	replyf(q, "FECREPEATS now %d", q->l->fec_repeats);
}

/* DATATOSEND and BUFFER, which mean the same. */
static void cmd_buffer(const struct request *q)
{
	if (q->params == NULL) {
		replyf(q, "%s %zu", q->kw, q->l->tx_len);
		return;
	}
	if (atoi(q->params) != 0) {
		reply_syntax_err(q);
		return;
	}
	q->l->tx_len = 0;
	replyf(q, "%s now 0", q->kw);
}

static void cmd_purgebuffer(const struct request *q)
{
	q->l->tx_len = 0;
	replyf(q, "PURGEBUFFER");
}

static void cmd_listen(const struct request *q)
{
	do_bool(q, &q->l->listening);
}

static void cmd_faststart(const struct request *q)
{
	do_bool(q, &q->l->fast_start);
}

static void cmd_autobreak(const struct request *q)
{
	do_bool(q, &q->l->auto_break);
}

static void cmd_fskonly(const struct request *q)
{
	do_bool(q, &q->l->fsk_only);
}

static void cmd_use600modes(const struct request *q)
{
	do_bool(q, &q->l->use_600_modes);
}

static void cmd_enablepingack(const struct request *q)
{
	do_bool(q, &q->l->enable_ping_ack);
}

static void cmd_drivelevel(const struct request *q)
{
	int level = q->rt->drive_level;
	if (do_number(q, &level, 0, 100))
		q->rt->drive_level = (uint8_t)level;
}

/*
 * BUSYDET, which was reachable from this program's own settings and not
 * from a guest's.
 * One validator, one path, and a client can set it exactly as ARIM
 * expects to.
 */
static void cmd_busydet(const struct request *q)
{
	(void)do_number(q, &q->rt->busy_det, 0, 10);
}

/*
 * ARQTIMEOUT: seconds of silence before giving up (link.h's
 * ardop_link::arq_timeout, enforced by rule 1.7 in core/link/link.c --
 * an active but unproductive IDLE/ACK exchange does not trip it, only
 * genuine silence does). Lives on the link, not the runtime, matching
 * AUTOBREAK just above: it is link.c's own timer that reads it.
 *
 * Pat's TNC client (wl2k-go/transport/ardop) sends this immediately
 * after PROTOCOLMODE during its own INITIALIZE handshake and, like
 * INITIALIZE itself, waits on the reply -- an unrecognised-command
 * FAULT here stopped a client's connect sequence dead, one step further
 * into it than the INITIALIZE gap.
 */
static void cmd_arqtimeout(const struct request *q)
{
	(void)do_number(q, &q->l->arq_timeout, 30, 240);
}

/*
 * IDLETIMEOUT: seconds with nothing productive -- no data delivered,
 * none queued to send -- before giving up anyway (link.h's
 * ardop_link::idle_timeout). Not an ARDOP host command; not in any
 * reference implementation's command list. ARQTIMEOUT deliberately
 * does not cover this case (its own doc comment, and rule 1.7's), so
 * a spec-faithful link has no opinion about a peer that stays
 * connected, alive, and silent forever -- correct per spec, and, on a
 * live field session, meant a human had to notice an active-but-
 * empty link and disconnect it by hand. This is that judgment call,
 * opted into locally: 0 disables it and restores the standard
 * behavior.
 */
static void cmd_idletimeout(const struct request *q)
{
	(void)do_number(q, &q->l->idle_timeout, 0, 600);
}

/*
 * POORTIMEOUT: seconds of a link so poor that hardly any data gets through
 * before giving up (link.h's ardop_link::poor_timeout). Like IDLETIMEOUT, not
 * an ARDOP host command but a local choice, and 0 disables it. Turning it on
 * takes effect with the next session.
 */
static void cmd_poortimeout(const struct request *q)
{
	(void)do_number(q, &q->l->poor_timeout, 0, 600);
}

static const char *cwid_name(const ardop_runtime *rt)
{
	if (!rt->want_cwid)
		return "FALSE";
	return rt->cwid_onoff ? "ONOFF" : "TRUE";
}

/*
 * CWID: a Morse identifier appended after an IDFRAME, in one of two
 * styles (TRUE: FSK mark/space tones; ONOFF: traditional on-off keying)
 * or disabled (FALSE). Three states, not a boolean, matching the
 * reference exactly. Like ARQTIMEOUT, this is on Pat's handshake path
 * and had to answer before the gap in what it *does* was reachable: the
 * value is stored and reported, but nothing generates the actual CW
 * audio yet (core/modem/modulate.c has no Morse keyer).
 */
static void cmd_cwid(const struct request *q)
{
	ardop_runtime *rt = q->rt;

	if (q->params == NULL) {
		replyf(q, "CWID %s", cwid_name(rt));
		return;
	}
	if (strcmp(q->params, "TRUE") == 0) {
		rt->want_cwid = true;
		rt->cwid_onoff = false;
	} else if (strcmp(q->params, "FALSE") == 0) {
		rt->want_cwid = false;
	} else if (strcmp(q->params, "ONOFF") == 0) {
		rt->want_cwid = true;
		rt->cwid_onoff = true;
	} else {
		reply_syntax_err(q);
		return;
	}
	replyf(q, "CWID now %s", cwid_name(rt));
}

/* --- queries / info ------------------------------------------------------ */

static void cmd_state(const struct request *q)
{
	if (q->params == NULL)
		replyf(q, "STATE %s", host_state_name(q->rt));
	else
		reply_syntax_err(q);
}

static void cmd_version(const struct request *q)
{
	replyf(q, "VERSION %s_%s", ARDOP_HOST_PRODUCT, ardop_build_id());
}

static void cmd_rdy(const struct request *q)
{
	(void)q;   /* no reply required. */
}

/*
 * INITIALIZE. docs/Host_Interface_Commands.md: "Performs initialization
 * of the modem. The first command that needs to be issued to the modem",
 * and it is the first line in every one of that document's three example
 * handshakes -- so a station that faults on it faults on the first thing
 * a client says to it.
 *
 * There is nothing left to do -- the runtime is already initialised by
 * the time any socket exists -- but the reply is not optional. The docs
 * say "None"; the reference source (src/common/HostInterface.c) says
 * SendReplyToHost("INITIALIZE") -- the bare keyword, echoed back -- and
 * that is the one that is right: Pat's TNC client (wl2k-go/transport/
 * ardop) blocks on its response channel for a reply whose command word
 * is INITIALIZE before it sends anything else, so a station that stays
 * silent here never gets a second command. Observed directly: Pat's
 * activity log stops dead at "INITIALIZE" and never reaches PROTOCOLMODE,
 * MYCALL or a connect attempt.
 */
static void cmd_initialize(const struct request *q)
{
	replyf(q, "INITIALIZE");
}

static const struct {
	const char *kw;
	void (*run)(const struct request *q);
} kCommands[] = {
	{"ABORT", cmd_abort},
	{"ARQBW", cmd_arqbw},
	{"ARQCALL", cmd_arqcall},
	{"ARQTIMEOUT", cmd_arqtimeout},
	{"AUTOBREAK", cmd_autobreak},
	{"BREAK", cmd_break},
	{"BUFFER", cmd_buffer},
	{"BUSYDET", cmd_busydet},
	{"CWID", cmd_cwid},
	{"DATATOSEND", cmd_buffer},
	{"DD", cmd_abort},
	{"DISCONNECT", cmd_disconnect},
	{"DRIVELEVEL", cmd_drivelevel},
	{"ENABLEPINGACK", cmd_enablepingack},
	{"FASTSTART", cmd_faststart},
	{"FECMODE", cmd_fecmode},
	{"FECREPEATS", cmd_fecrepeats},
	{"FECSEND", cmd_fecsend},
	{"FSKONLY", cmd_fskonly},
	{"GRIDSQUARE", cmd_gridsquare},
	{"IDLETIMEOUT", cmd_idletimeout},
	{"INITIALIZE", cmd_initialize},
	{"LISTEN", cmd_listen},
	{"MYAUX", cmd_myaux},
	{"MYCALL", cmd_mycall},
	{"POORTIMEOUT", cmd_poortimeout},
	{"PROTOCOLMODE", cmd_protocolmode},
	{"PURGEBUFFER", cmd_purgebuffer},
	{"RDY", cmd_rdy},
	{"SENDID", cmd_sendid},
	{"STATE", cmd_state},
	{"USE600MODES", cmd_use600modes},
	{"VERSION", cmd_version},
};

void ardop_host_command(ardop_runtime *rt, const char *line, uint64_t now,
			char *reply, size_t cap)
{
	if (cap == 0)
		return;
	reply[0] = '\0';

	/* Keep the original-case line (for the ARQCALL echo), and an uppercased
	 * copy to match and split -- the inherited code uppercases the whole
	 * command, params included. */
	char orig[3000];
	char up[3000];
	snprintf(orig, sizeof(orig), "%s", line);
	size_t n = 0;
	for (; orig[n] && n < sizeof(up) - 1; n++)
		up[n] = (char)toupper((unsigned char)orig[n]);
	up[n] = '\0';

	char *params = strchr(up, ' ');
	if (params) {
		*params++ = '\0';
		while (*params == ' ')
			params++;
		if (*params == '\0')
			params = NULL;
	}

	const struct request q = {
		.rt = rt, .l = &rt->link, .now = now,
		.orig = orig, .kw = up, .params = params,
		.reply = reply, .cap = cap,
	};
	for (size_t i = 0; i < sizeof kCommands / sizeof kCommands[0]; i++) {
		if (strcmp(up, kCommands[i].kw) == 0) {
			kCommands[i].run(&q);
			return;
		}
	}

	/* Unknown command. The reply text (typo and all) is the frozen wire
	 * string the inherited TNC sends. */
	replyf(&q, "FAULT CMD %s not recoginized", up);
}

/* --- data channel framing ------------------------------------------------ */

size_t ardop_host_data_frame(uint8_t *out, size_t cap, const char *tag,
			     const uint8_t *data, size_t len)
{
	size_t total = 2 + ARDOP_HOST_TAG_LEN + len;
	if (total > cap)
		return 0;
	size_t tagged = ARDOP_HOST_TAG_LEN + len;   /* the counted length. */
	out[0] = (uint8_t)(tagged >> 8);
	out[1] = (uint8_t)(tagged & 0xFF);
	memcpy(out + 2, tag, ARDOP_HOST_TAG_LEN);
	memcpy(out + 2 + ARDOP_HOST_TAG_LEN, data, len);
	return total;
}

bool ardop_host_data_parse(const uint8_t *buf, size_t avail,
			   const uint8_t **payload, size_t *payload_len,
			   size_t *consumed)
{
	if (avail < 2)
		return false;   /* need the length prefix. */
	size_t len = ((size_t)buf[0] << 8) | buf[1];
	if (avail < 2 + len)
		return false;   /* payload not fully arrived. */
	*payload = buf + 2;
	*payload_len = len;
	*consumed = 2 + len;
	return true;
}
