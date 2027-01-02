/* SPDX-License-Identifier: MIT */
#define _DEFAULT_SOURCE /* localtime_r, for --log's timestamped filenames. */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "shell/audio_devices.h"
#include "shell/backend_ma.h"
#include "shell/backend_null.h"
#include "shell/backend_tci.h"
#include "shell/host_tcp.h"
#include "shell/loop.h"
#include "shell/platform.h"
#include "shell/capture.h"
#include "shell/monitor.h"
#include "shell/rig_only.h"
#include "shell/rigctl_tcp.h"
#include "shell/runtime.h"
#include "shell/wavwriter.h"
#include "shell/sys.h"
#include "shell/ptt.h"
#include "shell/build.h"
#include "shell/telemetry_tcp.h"

#include "codec/frame.h"
#include "codec/stationid.h"
#include "link/link.h"

/**
 * @file main.c
 * @brief The assembled program: the pure core, a platform backend, one loop.
 *
 * This is the whole thing tied together and made runnable -- the point of the
 * rebuild (analysis/13 W2). It is intentionally small: parse a little config,
 * build a backend, wire the runtime's callbacks to it, and run the driver loop.
 * Everything of consequence -- the modem, the protocol, the timing -- is in the
 * core and is covered by the golden corpus and the in-process tests; this file
 * only chooses a backend and turns the crank.
 *
 * Usage:
 *   ardopb MYCALL [--listen] [--id] [--trace] [--host PORT]
 *          [--null [SECONDS] | --audio [CAPTURE PLAYBACK]]
 *          [--audio-backend NAME] [--ptt SPEC] [--list-devices]
 *
 * --id sends one ID frame at startup (a beacon), which with --null is a
 * hardware-free smoke test of the entire TX chain. --host opens the TCP command
 * channel (host.h) so a host app can drive the station. --telemetry opens the
 * one-way DSP observation stream (telemetry.h) a display attaches to; it is off
 * unless asked for, so the headless default computes nothing extra.
 */

/* The RS parity lengths every supported frame type uses. */
static const int kRSLens[] = {2, 4, 8, 16, 32, 36, 50, 64};
#define NUM_RSLENS ((int)(sizeof kRSLens / sizeof kRSLens[0]))

/* App context: routes the one observation stream to the backend / host / stdout. */
struct app {
	const ardop_platform_ops *ops;
	ardop_host_tcp *host;   /* NULL unless --host is given. */
	ardop_telemetry_tcp *tlm; /* NULL unless --telemetry is given. */
	ardop_capture *capture; /* NULL unless --capture is given. */
	ardop_wav_writer *rec;  /* NULL unless --record is given. */
	bool trace;             /* --trace: print every observation. */
};

/* The original receiver goes first, and the weak signal one when it misses. */
static const char *receiver_name(bool weak)
{
	return weak ? "weak" : "original";
}

/* What --trace prints about an observation. */
static void trace_observation(const ardop_obs *o)
{
	switch (o->kind) {
	case ARDOP_OBS_PTT:
		fprintf(stderr, "[obs] ptt %s\n", o->key ? "key" : "unkey");
		break;
	case ARDOP_OBS_STATE:
		fprintf(stderr, "[obs] state=%d remote=%s\n", o->state,
			o->remote);
		break;
	case ARDOP_OBS_MODE:
		fprintf(stderr, "[obs] mode=%d\n", o->mode);
		break;
	case ARDOP_OBS_BANDWIDTH:
		fprintf(stderr, "[obs] bandwidth=%d\n", o->bandwidth);
		break;
	case ARDOP_OBS_RX_FRAME:
		fprintf(stderr, "[obs] rx frame 0x%02x q=%d sn=%d found by %s",
			o->frame_type, o->quality, o->sn,
			receiver_name(o->weak_found));
		if (ardop_frame_is_data(o->frame_type))
			fprintf(stderr, ", read by %s",
				receiver_name(o->weak_read));
		fputc('\n', stderr);
		break;
	case ARDOP_OBS_RX_FRAME_BAD:
		fprintf(stderr, "[obs] rx frame 0x%02x FAILED, found by %s\n",
			o->frame_type, receiver_name(o->weak_found));
		break;
	case ARDOP_OBS_TX_FRAME:
		fprintf(stderr, "[obs] tx frame 0x%02x\n", o->frame_type);
		break;
	case ARDOP_OBS_BUSY:
		fprintf(stderr, "[obs] busy=%s\n", o->busy ? "yes" : "no");
		break;
	case ARDOP_OBS_BUFFER:
		fprintf(stderr, "[obs] buffer=%zu\n", o->buffer_len);
		break;
	case ARDOP_OBS_HOST_MSG:
	case ARDOP_OBS_RX_DATA:
	case ARDOP_OBS_LEADER:
		break;   /* Always printed, by app_observe(). */
	}
}

/* The single observer: performs the side-effects (PTT to the backend, host
 * messages and data to the TCP client) and, under --trace, logs everything. */
static void app_observe(void *ctx, const ardop_obs *o)
{
	struct app *a = ctx;

	switch (o->kind) {
	case ARDOP_OBS_PTT:
		if (a->ops->set_ptt)
			a->ops->set_ptt(a->ops->ctx, o->key);
		break;
	case ARDOP_OBS_HOST_MSG:
		printf("[host] %s\n", o->text);
		fflush(stdout);
		ardop_host_tcp_notify(a->host, o->text);   /* no-op if unconnected. */
		break;
	case ARDOP_OBS_RX_DATA:
		printf("[data] %s %zu bytes\n", o->tag, o->data_len);
		fflush(stdout);
		ardop_host_tcp_send_data(a->host, o->tag, o->data, o->data_len);
		break;
	case ARDOP_OBS_LEADER:
		/* Not behind --trace: this is the one line that tells an
		 * operator tuning a station whether anything was heard at all,
		 * and which way the dial is wrong. */
		fprintf(stderr, "leader: %+.0f Hz, S/N %d dB\n",
			(double)o->offset_hz, o->sn);
		break;
	default:
		break;
	}
	if (a->trace)
		trace_observation(o);
}

/* Surfaces the host command channel's own traffic -- what a client sent and
 * what it got back -- which app_observe() above never sees: ardop_obs only
 * carries the link's own unsolicited notifications, not the raw command/reply
 * exchange. Always on when
 * --host is given (not gated on --trace): this is the session narrative a
 * client's own log would otherwise be the only record of. */
static void app_host_watch(void *ctx, ardop_host_ev_kind kind,
			   const char *channel, const char *detail,
			   const char *reply)
{
	(void)ctx;
	switch (kind) {
	case ARDOP_HOST_EV_LISTENING:
		fprintf(stderr, "TNC interface listening on %s\n", detail);
		break;
	case ARDOP_HOST_EV_CONNECTED:
		fprintf(stderr, "%s client connected from %s\n", channel,
			detail[0] ? detail : "an unknown address");
		break;
	case ARDOP_HOST_EV_DISCONNECTED:
		fprintf(stderr, "%s client disconnected%s%s\n", channel,
			detail[0] ? " -- " : "", detail);
		break;
	case ARDOP_HOST_EV_REFUSED:
		fprintf(stderr,
			"refused a second %s client from %s -- one host at a "
			"time\n", channel,
			detail[0] ? detail : "an unknown address");
		break;
	case ARDOP_HOST_EV_COMMAND:
		if (reply && reply[0])
			fprintf(stderr, "[%s] %s -> %s\n", channel, detail, reply);
		else
			fprintf(stderr, "[%s] %s\n", channel, detail);
		break;
	}
}

static void usage(const char *me)
{
	fprintf(stderr,
		"usage: %s MYCALL [--listen] [--id] [--trace] [--host PORT]\n"
		"       [--telemetry [PORT]] [--capture FILE] [--record FILE]\n"
		"       [--log DIR]\n"
		"       [--null [SECONDS] | --audio [CAPTURE PLAYBACK]]\n"
		"       [--audio-backend NAME] [--ptt SPEC] [--list-devices]\n"
		"       [--tci [HOST:PORT]] [--tci-tail MS] [--rigctl PORT]\n"
		"       [--drive PERCENT] [--rig-only] [--monitor DEVICE]\n"
		"\n"
		"  --audio          the sound card. With no arguments, the\n"
		"                   system defaults; a device may be given by\n"
		"                   id or by name (see --list-devices).\n"
		"  --audio-backend  force one audio API: alsa, pulseaudio,\n"
		"                   jack, wasapi, coreaudio ... Auto-selected\n"
		"                   otherwise; use alsa to bypass PulseAudio.\n"
		"  --ptt SPEC       none | rts:DEV | dtr:DEV | rigctld:HOST:PORT |\n"
		"                   civ:DEV[:BAUD][@ADDR] | kenwood:DEV[:BAUD] |\n"
		"                   yaesu:DEV[:BAUD] | cm108 | flrig[:HOST:PORT]\n"
		"                   (a bare device path means rts:).\n"
		"  --tci            a radio over TCI, such as Thetis: audio,\n"
		"                   keying and tuning on one connection, with\n"
		"                   no --audio or --ptt. Default\n"
		"                   127.0.0.1:50001.\n"
		"  --tci-tail MS    how long to stay keyed after the last\n"
		"                   sample (default 80). Raise it if the far\n"
		"                   end misses the end of transmissions.\n"
		"  --rigctl PORT    with --tci, CAT or flrig: let Pat tune\n"
		"                   the radio through the modem, as if it were\n"
		"                   rigctld.\n"
		"  --rig-only       no modem and no audio: only tune and key the\n"
		"                   radio, through --rigctl, for another modem\n"
		"                   such as Mercury. With --tci or --ptt.\n"
		"  --monitor DEVICE no modem and no radio: only listen to a sound\n"
		"                   device that another modem uses, and send its\n"
		"                   waterfall and level to --telemetry PORT.\n"
		"  --drive PERCENT  transmit audio level, 1 to 100 (default 100).\n"
		"                   A host can change it with DRIVELEVEL.\n"
		"  --capture FILE   write every frame, and the session's\n"
		"                   narrative around them, to a .pcap file for\n"
		"                   offline review (make pcap-dump).\n"
		"  --record FILE    write raw RX audio (12 kHz mono WAV, the\n"
		"                   modem's own rate) for replay through\n"
		"                   --decodewav-style tools while trying a\n"
		"                   demodulator change.\n"
		"  --log DIR        write both of the above at once, under one\n"
		"                   timestamp (DIR/session-<ts>.pcap and .wav),\n"
		"                   so they can never end up out of step with\n"
		"                   each other. DIR is created if missing.\n"
		"                   Mutually exclusive with --capture/--record.\n"
		"  --parent         stop, and unkey, when standard input closes.\n"
		"                   For a program that runs the modem itself.\n"
		"  --list-devices   print the audio devices and exit.\n"
		"  --version        print the build identifier and exit.\n",
		me);
}

/* Which backend --null / --audio selected. */
enum backend_kind { BACKEND_NULL, BACKEND_MA, BACKEND_TCI };

/* rigctl_tcp.h's view of a radio on a CAT link or behind flrig. */
static uint64_t cat_get_freq(void *ctx)
{
	return ardop_ptt_get_freq(ctx);
}

static bool cat_set_freq(void *ctx, uint64_t hz)
{
	return ardop_ptt_set_freq(ctx, hz);
}

static bool cat_get_ptt(void *ctx)
{
	return ardop_ptt_keyed(ctx);
}

/* rigctl_tcp.h's view of the TCI backend. */
static uint64_t rig_get_freq(void *ctx)
{
	return ardop_backend_tci_freq(ctx);
}

static bool rig_set_freq(void *ctx, uint64_t hz)
{
	return ardop_backend_tci_set_freq(ctx, hz);
}

static bool rig_get_ptt(void *ctx)
{
	return ardop_backend_tci_keyed(ctx);
}

/* Tuning for a host program, but not until the closing ID of a session that is
 * over has gone out. Pat tunes back a second after a
 * session ends and waits only a second for the answer, so it is told yes and the
 * radio is tuned as soon as the ID is out. */
struct held_tune {
	ardop_rigctl_ops rig;
	const ardop_runtime *rt;
	uint64_t want;                               /* Hz; 0 for none. */
};

static bool tune_must_wait(const struct held_tune *h)
{
	return ardop_runtime_tx_active(h->rt) || h->rt->link.final_id_deadline != 0;
}

static uint64_t held_get_freq(void *ctx)
{
	const struct held_tune *h = ctx;
	return h->rig.get_freq(h->rig.ctx);
}

static bool held_set_freq(void *ctx, uint64_t hz)
{
	struct held_tune *h = ctx;
	/* Within a session the radio refuses while it transmits, as it should. */
	if (h->rt->link.state == ARDOP_LINK_DISC && tune_must_wait(h)) {
		h->want = hz;
		return true;
	}
	h->want = 0;
	return h->rig.set_freq(h->rig.ctx, hz);
}

static bool held_get_ptt(void *ctx)
{
	const struct held_tune *h = ctx;
	return h->rig.get_ptt(h->rig.ctx);
}

static void tune_if_held(struct held_tune *h)
{
	if (h->want == 0 || tune_must_wait(h))
		return;
	if (!h->rig.set_freq(h->rig.ctx, h->want))
		fprintf(stderr, "rigctl: the radio didn't tune to %llu Hz\n",
			(unsigned long long)h->want);
	h->want = 0;
}

static bool named_device_ok(const char *want, ardop_audio_match how)
{
	if (!want || !*want || !strcmp(want, "default")
	    || how == ARDOP_AUDIO_MATCH_ID || how == ARDOP_AUDIO_MATCH_NAME)
		return true;
	fprintf(stderr, "audio: no device called '%s'; see --list-devices\n",
		want);
	return false;
}

static int run_rig_only(enum backend_kind kind, ardop_tci_config *tci_cfg,
			const char *ptt_spec, uint16_t rigctl_port)
{
	ardop_ptt *ptt = NULL;
	ardop_tci_backend *tb = NULL;
	if (rigctl_port == 0 || kind == BACKEND_MA
	    || (kind != BACKEND_TCI && !ptt_spec)) {
		fprintf(stderr, "--rig-only needs --rigctl, and --tci or --ptt "
			"without --audio\n");
		return 2;
	}
	if (kind == BACKEND_TCI) {
		ardop_platform_ops unused;
		tci_cfg->no_audio = true;
		tb = ardop_backend_tci_open(tci_cfg, &unused);
		if (!tb)
			return 1;
	} else {
		ardop_ptt_config pc;
		if (!ardop_ptt_parse(ptt_spec, &pc))
			return 2;
		ptt = ardop_ptt_open(&pc);
		if (!ptt) {
			fprintf(stderr, "ptt: failed to open\n");
			return 1;
		}
		if (!ardop_ptt_has_freq(ptt)) {
			fprintf(stderr, "--rigctl needs --tci, or --ptt with "
				"civ:, kenwood:, yaesu: or flrig\n");
			ardop_ptt_close(ptt);
			return 2;
		}
	}
	int status = ardop_rig_only_run(rigctl_port, ptt, tb);
	ardop_backend_tci_close(tb);
	ardop_ptt_close(ptt);
	fprintf(stderr, "stopped.\n");
	return status;
}

static int run_monitor(const char *device, const char *audio_backend,
		       uint16_t port)
{
	if (port == 0) {
		fprintf(stderr, "--monitor needs --telemetry PORT\n");
		return 2;
	}
	static ardop_runtime rt;
	if (!ardop_runtime_init(&rt, kRSLens, NUM_RSLENS)) {
		fprintf(stderr, "runtime init failed\n");
		return 1;
	}
	const ardop_ma_config mc = {
		.capture_id = device,
		.backend_name = audio_backend,
		.capture_only = true,
	};
	ardop_platform_ops ops;
	ardop_ma_backend *mb = ardop_backend_ma_open(&mc, &ops);
	if (!mb)
		return 1;
	if (!named_device_ok(device, ardop_backend_ma_capture_match(mb))) {
		ardop_backend_ma_close(mb);
		return 1;
	}
	int status = ardop_monitor_run(port, &rt, mb, &ops);
	/* Not once it is faulted: see close_station(). */
	if (ardop_backend_ma_fault(mb) == ARDOP_FAULT_NONE)
		ardop_backend_ma_close(mb);
	fprintf(stderr, "stopped.\n");
	return status;
}

/* What the command line asked for. */
struct options {
	bool listen, send_id, trace, parent, rig_only, want_tlm, ma_null_device;
	enum backend_kind kind;
	uint64_t null_seconds;
	const char *cap;
	const char *play;
	const char *audio_backend;
	const char *ptt_spec;
	const char *monitor;
	const char *capture_path;
	const char *record_path;
	const char *log_dir;
	uint16_t host_port;
	uint16_t tlm_port;
	uint16_t rigctl_port;
	uint8_t drive;
	ardop_tci_config tci;
};

/* The command line, and how far we've read. */
struct args {
	int argc;
	char **argv;
	int i;
};

/* Whether the next n words are values rather than options. */
static bool values_follow(const struct args *a, int n)
{
	if (a->i + n >= a->argc)
		return false;
	for (int k = 1; k <= n; k++)
		if (a->argv[a->i + k][0] == '-')
			return false;
	return true;
}

static bool flag_option(struct options *o, const char *name)
{
	const struct { const char *name; bool *on; } flags[] = {
		{"--listen", &o->listen},
		{"--id", &o->send_id},
		{"--trace", &o->trace},
		{"--rig-only", &o->rig_only},
		{"--parent", &o->parent},
	};
	for (size_t i = 0; i < sizeof flags / sizeof flags[0]; i++) {
		if (!strcmp(name, flags[i].name)) {
			*flags[i].on = true;
			return true;
		}
	}
	return false;
}

/* The options that choose the backend. */
static bool backend_option(struct options *o, struct args *a, const char *name)
{
	if (!strcmp(name, "--null")) {
		o->kind = BACKEND_NULL;
		if (values_follow(a, 1))
			o->null_seconds = (uint64_t)strtoul(a->argv[++a->i],
							    NULL, 10);
	} else if (!strcmp(name, "--audio")) {
		o->kind = BACKEND_MA;
		/* Both device selectors or neither. */
		if (values_follow(a, 2)) {
			o->cap = a->argv[++a->i];
			o->play = a->argv[++a->i];
		}
	} else if (!strcmp(name, "--audio-null-device")) {
		/* Test hook: miniaudio's synthetic device, so the whole
		 * ring / resampler / drain path runs in CI. */
		o->kind = BACKEND_MA;
		o->ma_null_device = true;
	} else if (!strcmp(name, "--tci")) {
		o->kind = BACKEND_TCI;
		if (values_follow(a, 1))
			o->tci.address = a->argv[++a->i];
	} else {
		return false;
	}
	return true;
}

/* The options that can't do without a value. OPT_NO_VALUE if it is missing. */
enum opt_result { OPT_OK, OPT_UNKNOWN, OPT_NO_VALUE, OPT_BAD_VALUE };

static enum opt_result value_option(struct options *o, struct args *a,
				    const char *name)
{
	const struct { const char *name; const char **text; uint16_t *port; } t[] = {
		{"--audio-backend", &o->audio_backend, NULL},
		{"--ptt", &o->ptt_spec, NULL},
		{"--monitor", &o->monitor, NULL},
		{"--capture", &o->capture_path, NULL},
		{"--record", &o->record_path, NULL},
		{"--log", &o->log_dir, NULL},
		{"--host", NULL, &o->host_port},
		{"--rigctl", NULL, &o->rigctl_port},
	};
	size_t n = sizeof t / sizeof t[0];
	size_t i = 0;
	while (i < n && strcmp(name, t[i].name) != 0)
		i++;
	bool tail = !strcmp(name, "--tci-tail");
	if (i == n && !tail)
		return OPT_UNKNOWN;
	if (a->i + 1 >= a->argc)
		return OPT_NO_VALUE;
	const char *value = a->argv[++a->i];

	if (tail) {
		unsigned long ms = strtoul(value, NULL, 10);
		if (ms > 1000) {
			fprintf(stderr, "--tci-tail: at most 1000\n");
			return OPT_BAD_VALUE;
		}
		o->tci.tail_ms = (unsigned)ms;
	} else if (t[i].text) {
		*t[i].text = value;
	} else if (t[i].port) {
		*t[i].port = (uint16_t)strtoul(value, NULL, 10);
	}
	return OPT_OK;
}

static enum opt_result parse_option(struct options *o, struct args *a)
{
	const char *name = a->argv[a->i];

	if (flag_option(o, name) || backend_option(o, a, name))
		return OPT_OK;
	if (!strcmp(name, "--telemetry")) {
		o->want_tlm = true;
		if (values_follow(a, 1))
			o->tlm_port = (uint16_t)strtoul(a->argv[++a->i], NULL,
							10);
		return OPT_OK;
	}
	if (!strcmp(name, "--drive")) {
		unsigned long v = a->i + 1 < a->argc
			? strtoul(a->argv[++a->i], NULL, 10) : 0;
		if (v < 1 || v > 100) {
			fprintf(stderr, "--drive: 1 to 100\n");
			return OPT_BAD_VALUE;
		}
		o->drive = (uint8_t)v;
		return OPT_OK;
	}
	return value_option(o, a, name);
}

/* Reads everything after the callsign. False, having said why, if it is no good. */
static bool parse_options(struct options *o, int argc, char **argv)
{
	for (struct args a = {argc, argv, 2}; a.i < argc; a.i++) {
		const char *name = argv[a.i];
		switch (parse_option(o, &a)) {
		case OPT_OK:
			break;
		case OPT_BAD_VALUE:
			return false;
		case OPT_UNKNOWN:
			fprintf(stderr, "unknown option: %s\n", name);
			usage(argv[0]);
			return false;
		case OPT_NO_VALUE:
			usage(argv[0]);
			return false;
		}
	}
	if (o->kind == BACKEND_TCI && o->ptt_spec) {
		fprintf(stderr, "--tci keys the radio itself; leave out --ptt\n");
		return false;
	}
	return true;
}

/* --version and --list-devices, which answer and are done. -1 if neither is
 * there, or else what to exit with. */
static int answer_and_exit(int argc, char **argv)
{
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--version")) {
			char line[160];
			printf("%s\n",
			       ardop_build_line("ardopb", line, sizeof line));
			return 0;
		}
		if (!strcmp(argv[i], "--list-devices")) {
			const char *be = NULL;
			for (int j = 1; j < argc - 1; j++)
				if (!strcmp(argv[j], "--audio-backend"))
					be = argv[j + 1];
			return ardop_audio_print_devices(be) ? 0 : 1;
		}
	}
	return -1;
}

/* --log DIR is sugar for --capture/--record sharing one timestamp, so
 * the two files can never drift apart the way a hand-picked pair of
 * names can (a session recorded under one callsign's filename that
 * turns out, on inspection, to hold a different one). Built here, once
 * argv is fully parsed, so the ordinary --capture/--record paths
 * need no special-casing. 0, or what to exit with. */
static int name_log_files(struct options *o)
{
	static char capture_path[600];
	static char record_path[600];

	if (!o->log_dir)
		return 0;
	if (o->capture_path || o->record_path) {
		fprintf(stderr, "--log cannot be combined with --capture or "
			"--record\n");
		return 2;
	}
	if (!ardop_mkdir_p(o->log_dir)) {
		fprintf(stderr, "--log: cannot create %s\n", o->log_dir);
		return 1;
	}
	time_t t = (time_t)(ardop_wall_ms() / 1000u);
	struct tm tmv;
	localtime_r(&t, &tmv);
	char stamp[32];
	strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);

	snprintf(capture_path, sizeof capture_path, "%s/session-%s.pcap",
		 o->log_dir, stamp);
	snprintf(record_path, sizeof record_path, "%s/session-%s.wav",
		 o->log_dir, stamp);
	o->capture_path = capture_path;
	o->record_path = record_path;
	return 0;
}

/* Everything that is open while the modem runs. */
struct station {
	ardop_runtime *rt;
	ardop_platform_ops ops;
	ardop_null_backend nb;
	ardop_ma_backend *mb;     /* NULL unless --audio. */
	ardop_tci_backend *tb;    /* NULL unless --tci. */
	ardop_ptt *ptt;           /* NULL unless --audio. */
	ardop_rigctl_tcp *rig;    /* NULL unless --rigctl. */
	struct held_tune tune;
	struct app app;
};

static bool init_runtime(ardop_runtime *rt, const struct options *o,
			 const char *mycall)
{
	if (!ardop_runtime_init(rt, kRSLens, NUM_RSLENS)) {
		fprintf(stderr, "runtime init failed\n");
		return false;
	}
	if (ardop_stationid_from_str(mycall, &rt->link.mycall)
	    != ARDOP_STATIONID_OK) {
		fprintf(stderr, "invalid callsign: %s\n", mycall);
		return false;
	}
	rt->link.bw_setting = ARDOP_ARQ_BW_2000_MAX;
	rt->link.listening = o->listen;
	rt->drive_level = o->drive;
	return true;
}

/* PTT is built first and independently: the keying method and the audio
 * device are unrelated in reality, so an operator can pair any
 * interface with any radio. 0, or what to exit with. */
static int open_ptt(struct station *s, const struct options *o)
{
	if (o->kind == BACKEND_MA) {
		ardop_ptt_config pc;
		if (!ardop_ptt_parse(o->ptt_spec, &pc))
			return 2;
		s->ptt = ardop_ptt_open(&pc);
		if (!s->ptt) {
			fprintf(stderr, "ptt: failed to open\n");
			return 1;
		}
	}
	if (o->rigctl_port != 0 && o->kind != BACKEND_TCI
	    && !ardop_ptt_has_freq(s->ptt)) {
		fprintf(stderr, "--rigctl needs --tci, or --ptt with civ:, "
			"kenwood:, yaesu: or flrig\n");
		ardop_ptt_close(s->ptt);
		return 2;
	}
	return 0;
}

static bool open_sound_card(struct station *s, const struct options *o)
{
	const ardop_ma_config mc = {
		.capture_id = o->cap,
		.playback_id = o->play,
		.ptt = s->ptt,
		.use_null_device = o->ma_null_device,
		.backend_name = o->audio_backend,
	};
	s->mb = ardop_backend_ma_open(&mc, &s->ops);
	if (!s->mb) {
		ardop_ptt_close(s->ptt);
		return false;
	}
	/* The backend falls back to the system default. Keying a radio
	 * while playing into the computer's own speakers is never what
	 * someone who named a device wanted. */
	if (!named_device_ok(o->cap, ardop_backend_ma_capture_match(s->mb))
	    || !named_device_ok(o->play,
				ardop_backend_ma_playback_match(s->mb))) {
		ardop_backend_ma_close(s->mb);
		ardop_ptt_close(s->ptt);
		return false;
	}
	return true;
}

static bool open_backend(struct station *s, const struct options *o)
{
	switch (o->kind) {
	case BACKEND_NULL:
		ardop_backend_null_init(&s->nb, &s->ops,
					o->null_seconds * ARDOP_MOD_SAMPLE_RATE);
		s->nb.verbose = true;
		s->nb.realtime = (o->host_port != 0);   /* live pacing for host use. */
		fprintf(stderr, "backend: null (%llu s)\n",
			(unsigned long long)o->null_seconds);
		return true;

	case BACKEND_MA:
		return open_sound_card(s, o);

	case BACKEND_TCI:
		s->tb = ardop_backend_tci_open(&o->tci, &s->ops);
		return s->tb != NULL;
	}
	return false;
}

/* Lets a host program tune the radio (--rigctl). */
static bool open_rigctl(struct station *s, const struct options *o)
{
	if (o->rigctl_port == 0)
		return true;
	if (o->kind == BACKEND_TCI)
		s->tune.rig = (ardop_rigctl_ops){
			.ctx = s->tb,
			.get_freq = rig_get_freq,
			.set_freq = rig_set_freq,
			.get_ptt = rig_get_ptt,
		};
	else
		s->tune.rig = (ardop_rigctl_ops){
			.ctx = s->ptt,
			.get_freq = cat_get_freq,
			.set_freq = cat_set_freq,
			.get_ptt = cat_get_ptt,
		};
	const ardop_rigctl_ops ro = {
		.ctx = &s->tune,
		.get_freq = held_get_freq,
		.set_freq = held_set_freq,
		.get_ptt = held_get_ptt,
	};
	s->rig = ardop_rigctl_tcp_open(o->rigctl_port, &ro);
	if (s->rig)
		return true;
	if (s->mb)
		ardop_backend_ma_close(s->mb);
	ardop_ptt_close(s->ptt);
	ardop_backend_tci_close(s->tb);
	return false;
}

/* 0, or what to exit with. */
static int open_telemetry(struct station *s, const struct options *o)
{
	if (!o->want_tlm)
		return 0;
	/* Default the telemetry port to host_port + 2, clear of the command and
	 * data ports (PORT and PORT + 1). */
	uint16_t port = o->tlm_port;
	if (port == 0) {
		if (o->host_port == 0) {
			fprintf(stderr, "--telemetry needs a port when "
				"--host is not given\n");
			return 2;
		}
		port = (uint16_t)(o->host_port + 2);
	}
	s->app.tlm = ardop_telemetry_tcp_open(port);
	if (!s->app.tlm) {
		fprintf(stderr, "telemetry: failed to open port %u\n",
			(unsigned)port);
		return 1;
	}
	ardop_telemetry_tcp_attach(s->app.tlm, s->rt);
	return 0;
}

/* Connects the runtime's observations to whoever wants them. 0, or what to exit
 * with. */
static int open_observers(struct station *s, const struct options *o)
{
	s->app.ops = &s->ops;
	s->app.trace = o->trace;
	if (o->host_port != 0) {
		s->app.host = ardop_host_tcp_open(o->host_port);
		if (!s->app.host) {
			fprintf(stderr, "host: failed to open port %u\n",
				(unsigned)o->host_port);
			return 1;
		}
		ardop_host_tcp_observe(s->app.host, app_host_watch, &s->app);
	}
	int status = open_telemetry(s, o);
	if (status != 0)
		return status;
	if (o->capture_path) {
		s->app.capture = ardop_capture_open(o->capture_path);
		if (!s->app.capture) {
			fprintf(stderr, "capture: cannot open %s\n",
				o->capture_path);
			return 1;
		}
		ardop_runtime_set_capture(s->rt, s->app.capture);
	}
	if (o->record_path) {
		s->app.rec = ardop_wav_writer_open(o->record_path);
		if (!s->app.rec) {
			fprintf(stderr, "record: cannot open %s\n",
				o->record_path);
			return 1;
		}
	}
	ardop_runtime_observe(s->rt, app_observe, &s->app);
	return 0;
}

/* Serves the host command channel, and cancels a call if its client left. */
static void service_host(struct station *s, uint64_t now, bool *was_connected)
{
	if (!s->app.host)
		return;
	ardop_host_tcp_service(s->app.host, s->rt, now);

	/*
	 * Pat has no host command that cancels a call in
	 * progress (confirmed live) --
	 * dropping the TNC connection is the only cancellation
	 * signal it ever gives. A client that leaves mid-call,
	 * before anyone has answered, is the one case this
	 * loop can resolve on its own. Scoped to ISS_CON_REQ
	 * because any other state is a real
	 * session an operator or a reconnecting guest may
	 * still want.
	 */
	bool connected = ardop_host_tcp_client_connected(s->app.host);
	if (*was_connected && !connected
	    && s->rt->link.state == ARDOP_LINK_ISS_CON_REQ) {
		const ardop_host_cmd abort_cmd = {.kind = ARDOP_CMD_ABORT};
		ardop_runtime_host(s->rt, &abort_cmd, now);
	}
	*was_connected = connected;
}

/*
 * Device faults are polled here rather than signalled through
 * ardop_platform_ops, because the reaction is policy and
 * loop.c must hold none. A modem that believes it is
 * transmitting into a device that has gone away must not keep
 * feeding the link.
 */
static bool stopped_by_fault(struct station *s, uint64_t now)
{
	ardop_fault f = ARDOP_FAULT_NONE;
	if (s->mb)
		f = ardop_backend_ma_fault(s->mb);
	else if (s->tb)
		f = ardop_backend_tci_fault(s->tb);
	if (f == ARDOP_FAULT_NONE)
		f = ardop_ptt_fault(s->ptt);
	if (f == ARDOP_FAULT_NONE)
		return false;

	fprintf(stderr, "\nfault: %s -- aborting the session "
		"and unkeying\n", ardop_fault_str(f));
	const ardop_host_cmd disc = {.kind = ARDOP_CMD_DISCONNECT};
	ardop_runtime_host(s->rt, &disc, now);
	if (s->ops.set_ptt)
		s->ops.set_ptt(s->ops.ctx, false);
	ardop_host_tcp_notify(s->app.host, "FAULT device lost");
	return true;
}

/* The driver loop, interleaved with servicing the host command channel
 * (which runs ardop_host_command against the runtime between audio
 * blocks). Equivalent to ardop_loop_run when there is no host server. */
static void run_station(struct station *s)
{
	ardop_loop lp;
	ardop_loop_init(&lp, s->rt, &s->ops);
	lp.rec = s->app.rec;
	if (s->mb)
		lp.block = ardop_backend_ma_block(s->mb);
	if (s->tb)
		lp.block = ardop_backend_tci_block(s->tb);

	bool host_was_connected = false;
	while (!ardop_stop_requested()
	       && !(s->ops.should_stop && s->ops.should_stop(s->ops.ctx))) {
		service_host(s, lp.t, &host_was_connected);
		ardop_telemetry_tcp_service(s->app.tlm, s->rt);
		ardop_rigctl_tcp_service(s->rig);
		tune_if_held(&s->tune);
		ardop_loop_step(&lp);
		if (stopped_by_fault(s, lp.t))
			break;
	}
}

static void close_station(struct station *s)
{
	if (s->app.host)
		ardop_host_tcp_close(s->app.host);
	ardop_telemetry_tcp_close(s->app.tlm);
	ardop_capture_close(s->app.capture);
	ardop_wav_writer_close(s->app.rec);
	ardop_rigctl_tcp_close(s->rig);
	ardop_backend_tci_close(s->tb);
	/*
	 * A faulted device is not safe to close gracefully: ardop_backend_ma_
	 * close() joins the device's worker thread with no timeout of its
	 * own, and a device that stopped responding (the fault this branch
	 * exists for) can leave that join blocked forever -- confirmed live,
	 * against a real re-enumerated USB card (backend_ma.c's own comment
	 * on ardop_backend_ma_close has the full account, including why the
	 * fix does not belong in that function: it is also called by the
	 * device manager to rebuild a backend without exiting the process,
	 * where skipping the close corrupts the *next* open instead). ardopb
	 * has no such caller past this point -- it is exiting regardless --
	 * so skipping the close and letting process exit reclaim the device
	 * handles is safe here specifically.
	 */
	if (s->mb && ardop_backend_ma_fault(s->mb) == ARDOP_FAULT_NONE)
		ardop_backend_ma_close(s->mb);
	/* After the backends: unkeying must outlive the device that keyed. */
	ardop_ptt_close(s->ptt);
}

int main(int argc, char **argv)
{
	/* On Windows, what the desktop app started us to say reached it only when
	 * we stopped. stderr should not be buffered in the first place. */
	setvbuf(stderr, NULL, _IONBF, 0);

	int status = answer_and_exit(argc, argv);
	if (status >= 0)
		return status;
	if (argc < 2) {
		usage(argv[0]);
		return 2;
	}

	struct options o = {
		.kind = BACKEND_NULL,
		.null_seconds = 5,
		.drive = 100,
		.tci = {.tail_ms = ARDOP_TCI_DEFAULT_TAIL_MS},
	};
	if (!parse_options(&o, argc, argv))
		return 2;
	status = name_log_files(&o);
	if (status != 0)
		return status;

	/* Before any device is opened: an interrupt must be able to unkey. PTT
	 * over a CAT link does not fall when the process dies -- the rig never
	 * learns the controller is gone -- so leaving on Ctrl-C would leave a
	 * transmitter keyed. */
	ardop_install_signal_handlers();
	if (o.parent && !ardop_stop_when_stdin_closes()) {
		fprintf(stderr, "--parent: cannot watch standard input\n");
		return 1;
	}

	if (o.rig_only)
		return run_rig_only(o.kind, &o.tci, o.ptt_spec, o.rigctl_port);
	if (o.monitor)
		return run_monitor(o.monitor, o.audio_backend, o.tlm_port);

	static ardop_runtime rt;
	static struct station s;
	s.rt = &rt;
	s.tune.rt = &rt;
	if (!init_runtime(&rt, &o, argv[1]))
		return 1;
	status = open_ptt(&s, &o);
	if (status != 0)
		return status;
	if (!open_backend(&s, &o) || !open_rigctl(&s, &o))
		return 1;
	status = open_observers(&s, &o);
	if (status != 0)
		return status;

	if (o.send_id) {
		const ardop_host_cmd id = {.kind = ARDOP_CMD_SEND_ID};
		ardop_runtime_host(&rt, &id, 0);
	}
	run_station(&s);
	close_station(&s);
	fprintf(stderr, "stopped.\n");
	return 0;
}
