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
#include "shell/rig_only.h"
#include "shell/rigctl_tcp.h"
#include "shell/runtime.h"
#include "shell/wavwriter.h"
#include "shell/sys.h"
#include "shell/ptt.h"
#include "shell/build.h"
#include "shell/telemetry_tcp.h"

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

/* The single observer: performs the side-effects (PTT to the backend, host
 * messages and data to the TCP client) and, under --trace, logs everything. */
static void app_observe(void *ctx, const ardop_obs *o)
{
	struct app *a = ctx;

	switch (o->kind) {
	case ARDOP_OBS_PTT:
		if (a->ops->set_ptt)
			a->ops->set_ptt(a->ops->ctx, o->key);
		if (a->trace)
			fprintf(stderr, "[obs] ptt %s\n", o->key ? "key" : "unkey");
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
	case ARDOP_OBS_STATE:
		if (a->trace)
			fprintf(stderr, "[obs] state=%d remote=%s\n", o->state,
				o->remote);
		break;
	case ARDOP_OBS_MODE:
		if (a->trace)
			fprintf(stderr, "[obs] mode=%d\n", o->mode);
		break;
	case ARDOP_OBS_BANDWIDTH:
		if (a->trace)
			fprintf(stderr, "[obs] bandwidth=%d\n", o->bandwidth);
		break;
	case ARDOP_OBS_RX_FRAME:
		if (a->trace)
			fprintf(stderr, "[obs] rx frame 0x%02x q=%d sn=%d\n",
				o->frame_type, o->quality, o->sn);
		break;
	case ARDOP_OBS_LEADER:
		/* Not behind --trace: this is the one line that tells an
		 * operator tuning a station whether anything was heard at all,
		 * and which way the dial is wrong. */
		fprintf(stderr, "leader: %+.0f Hz, S/N %d dB\n",
			(double)o->offset_hz, o->sn);
		break;
	case ARDOP_OBS_RX_FRAME_BAD:
		if (a->trace)
			fprintf(stderr, "[obs] rx frame 0x%02x FAILED\n",
				o->frame_type);
		break;
	case ARDOP_OBS_TX_FRAME:
		if (a->trace)
			fprintf(stderr, "[obs] tx frame 0x%02x\n", o->frame_type);
		break;
	case ARDOP_OBS_BUSY:
		if (a->trace)
			fprintf(stderr, "[obs] busy=%s\n", o->busy ? "yes" : "no");
		break;
	case ARDOP_OBS_BUFFER:
		if (a->trace)
			fprintf(stderr, "[obs] buffer=%zu\n", o->buffer_len);
		break;
	}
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
		"       [--drive PERCENT] [--rig-only]\n"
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

int main(int argc, char **argv)
{
	/* On Windows, what the desktop app started us to say reached it only when
	 * we stopped. stderr should not be buffered in the first place. */
	setvbuf(stderr, NULL, _IONBF, 0);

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

	if (argc < 2) {
		usage(argv[0]);
		return 2;
	}
	const char *mycall = argv[1];

	bool listen = false, send_id = false, trace = false;
	enum backend_kind kind = BACKEND_NULL;
	uint64_t null_seconds = 5;
	const char *cap = NULL, *play = NULL, *ptt_spec = NULL;
	const char *capture_path = NULL;
	const char *record_path = NULL;
	const char *log_dir = NULL;
	uint16_t host_port = 0;
	uint16_t tlm_port = 0;
	uint16_t rigctl_port = 0;
	uint8_t drive = 100;
	ardop_tci_config tci_cfg = {.tail_ms = ARDOP_TCI_DEFAULT_TAIL_MS};
	bool want_tlm = false;
	bool parent = false;
	bool rig_only = false;
	bool ma_null_device = false;
	const char *audio_backend = NULL;

	for (int i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "--listen")) {
			listen = true;
		} else if (!strcmp(argv[i], "--id")) {
			send_id = true;
		} else if (!strcmp(argv[i], "--trace")) {
			trace = true;
		} else if (!strcmp(argv[i], "--null")) {
			kind = BACKEND_NULL;
			if (i + 1 < argc && argv[i + 1][0] != '-')
				null_seconds = (uint64_t)strtoul(argv[++i],
								 NULL, 10);
		} else if (!strcmp(argv[i], "--audio")) {
			kind = BACKEND_MA;
			/* Both device selectors or neither. */
			if (i + 2 < argc && argv[i + 1][0] != '-'
			    && argv[i + 2][0] != '-') {
				cap = argv[++i];
				play = argv[++i];
			}
		} else if (!strcmp(argv[i], "--audio-null-device")) {
			/* Test hook: miniaudio's synthetic device, so the whole
			 * ring / resampler / drain path runs in CI. */
			kind = BACKEND_MA;
			ma_null_device = true;
		} else if (!strcmp(argv[i], "--audio-backend")) {
			if (i + 1 >= argc) {
				usage(argv[0]);
				return 2;
			}
			audio_backend = argv[++i];
		} else if (!strcmp(argv[i], "--ptt")) {
			if (i + 1 >= argc) {
				usage(argv[0]);
				return 2;
			}
			ptt_spec = argv[++i];
		} else if (!strcmp(argv[i], "--host")) {
			if (i + 1 >= argc) {
				usage(argv[0]);
				return 2;
			}
			host_port = (uint16_t)strtoul(argv[++i], NULL, 10);
		} else if (!strcmp(argv[i], "--tci")) {
			kind = BACKEND_TCI;
			if (i + 1 < argc && argv[i + 1][0] != '-')
				tci_cfg.address = argv[++i];
		} else if (!strcmp(argv[i], "--tci-tail")) {
			if (i + 1 >= argc) {
				usage(argv[0]);
				return 2;
			}
			unsigned long ms = strtoul(argv[++i], NULL, 10);
			if (ms > 1000) {
				fprintf(stderr, "--tci-tail: at most 1000\n");
				return 2;
			}
			tci_cfg.tail_ms = (unsigned)ms;
		} else if (!strcmp(argv[i], "--drive")) {
			unsigned long v = i + 1 < argc
				? strtoul(argv[++i], NULL, 10) : 0;
			if (v < 1 || v > 100) {
				fprintf(stderr, "--drive: 1 to 100\n");
				return 2;
			}
			drive = (uint8_t)v;
		} else if (!strcmp(argv[i], "--rigctl")) {
			if (i + 1 >= argc) {
				usage(argv[0]);
				return 2;
			}
			rigctl_port = (uint16_t)strtoul(argv[++i], NULL, 10);
		} else if (!strcmp(argv[i], "--rig-only")) {
			rig_only = true;
		} else if (!strcmp(argv[i], "--parent")) {
			parent = true;
		} else if (!strcmp(argv[i], "--telemetry")) {
			want_tlm = true;
			if (i + 1 < argc && argv[i + 1][0] != '-')
				tlm_port = (uint16_t)strtoul(argv[++i], NULL,
							     10);
		} else if (!strcmp(argv[i], "--capture")) {
			if (i + 1 >= argc) {
				usage(argv[0]);
				return 2;
			}
			capture_path = argv[++i];
		} else if (!strcmp(argv[i], "--record")) {
			if (i + 1 >= argc) {
				usage(argv[0]);
				return 2;
			}
			record_path = argv[++i];
		} else if (!strcmp(argv[i], "--log")) {
			if (i + 1 >= argc) {
				usage(argv[0]);
				return 2;
			}
			log_dir = argv[++i];
		} else {
			fprintf(stderr, "unknown option: %s\n", argv[i]);
			usage(argv[0]);
			return 2;
		}
	}

	if (kind == BACKEND_TCI && ptt_spec) {
		fprintf(stderr, "--tci keys the radio itself; leave out --ptt\n");
		return 2;
	}
	/* --log DIR is sugar for --capture/--record sharing one timestamp, so
	 * the two files can never drift apart the way a hand-picked pair of
	 * names can (a session recorded under one callsign's filename that
	 * turns out, on inspection, to hold a different one). Built here, once
	 * argv is fully parsed, so the ordinary --capture/--record paths below
	 * need no special-casing. */
	char log_capture_path[600], log_record_path[600];
	if (log_dir) {
		if (capture_path || record_path) {
			fprintf(stderr,
				"--log cannot be combined with --capture or "
				"--record\n");
			return 2;
		}
		if (!ardop_mkdir_p(log_dir)) {
			fprintf(stderr, "--log: cannot create %s\n", log_dir);
			return 1;
		}
		time_t t = (time_t)(ardop_wall_ms() / 1000u);
		struct tm tmv;
		localtime_r(&t, &tmv);
		char stamp[32];
		strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);

		snprintf(log_capture_path, sizeof log_capture_path,
			 "%s/session-%s.pcap", log_dir, stamp);
		snprintf(log_record_path, sizeof log_record_path,
			 "%s/session-%s.wav", log_dir, stamp);
		capture_path = log_capture_path;
		record_path = log_record_path;
	}

	/* Before any device is opened: an interrupt must be able to unkey. PTT
	 * over a CAT link does not fall when the process dies -- the rig never
	 * learns the controller is gone -- so leaving on Ctrl-C would leave a
	 * transmitter keyed. */
	ardop_install_signal_handlers();
	if (parent && !ardop_stop_when_stdin_closes()) {
		fprintf(stderr, "--parent: cannot watch standard input\n");
		return 1;
	}

	if (rig_only)
		return run_rig_only(kind, &tci_cfg, ptt_spec, rigctl_port);

	static ardop_runtime rt;
	if (!ardop_runtime_init(&rt, kRSLens, NUM_RSLENS)) {
		fprintf(stderr, "runtime init failed\n");
		return 1;
	}
	if (ardop_stationid_from_str(mycall, &rt.link.mycall)
	    != ARDOP_STATIONID_OK) {
		fprintf(stderr, "invalid callsign: %s\n", mycall);
		return 1;
	}
	rt.link.bw_setting = ARDOP_ARQ_BW_2000_MAX;
	rt.link.listening = listen;
	rt.drive_level = drive;

	/* PTT is built first and independently: the keying method and the audio
	 * device are unrelated in reality, so an operator can pair any
	 * interface with any radio. */
	ardop_ptt *ptt = NULL;
	if (kind == BACKEND_MA) {
		ardop_ptt_config pc;
		if (!ardop_ptt_parse(ptt_spec, &pc))
			return 2;
		ptt = ardop_ptt_open(&pc);
		if (!ptt) {
			fprintf(stderr, "ptt: failed to open\n");
			return 1;
		}
	}
	if (rigctl_port != 0 && kind != BACKEND_TCI && !ardop_ptt_has_freq(ptt)) {
		fprintf(stderr, "--rigctl needs --tci, or --ptt with civ:, "
			"kenwood:, yaesu: or flrig\n");
		ardop_ptt_close(ptt);
		return 2;
	}

	/* Build the backend and its ops. */
	ardop_platform_ops ops;
	ardop_null_backend nb;
	ardop_ma_backend *mb = NULL;
	ardop_tci_backend *tb = NULL;
	switch (kind) {
	case BACKEND_NULL:
		ardop_backend_null_init(&nb, &ops,
					null_seconds * ARDOP_MOD_SAMPLE_RATE);
		nb.verbose = true;
		nb.realtime = (host_port != 0);   /* live pacing for host use. */
		fprintf(stderr, "backend: null (%llu s)\n",
			(unsigned long long)null_seconds);
		break;

	case BACKEND_MA: {
		ardop_ma_config mc = {
			.capture_id = cap,
			.playback_id = play,
			.ptt = ptt,
			.use_null_device = ma_null_device,
			.backend_name = audio_backend,
		};
		mb = ardop_backend_ma_open(&mc, &ops);
		if (!mb) {
			ardop_ptt_close(ptt);
			return 1;
		}
		/* The backend falls back to the system default. Keying a radio
		 * while playing into the computer's own speakers is never what
		 * someone who named a device wanted. */
		if (!named_device_ok(cap, ardop_backend_ma_capture_match(mb))
		    || !named_device_ok(play,
					ardop_backend_ma_playback_match(mb))) {
			ardop_backend_ma_close(mb);
			ardop_ptt_close(ptt);
			return 1;
		}
		break;
	}

	case BACKEND_TCI:
		tb = ardop_backend_tci_open(&tci_cfg, &ops);
		if (!tb)
			return 1;
		break;
	}

	ardop_rigctl_tcp *rig = NULL;
	struct held_tune tune = {.rt = &rt};
	if (rigctl_port != 0) {
		tune.rig = (ardop_rigctl_ops){
			.ctx = tb,
			.get_freq = rig_get_freq,
			.set_freq = rig_set_freq,
			.get_ptt = rig_get_ptt,
		};
		if (kind != BACKEND_TCI)
			tune.rig = (ardop_rigctl_ops){
				.ctx = ptt,
				.get_freq = cat_get_freq,
				.set_freq = cat_set_freq,
				.get_ptt = cat_get_ptt,
			};
		const ardop_rigctl_ops ro = {
			.ctx = &tune,
			.get_freq = held_get_freq,
			.set_freq = held_set_freq,
			.get_ptt = held_get_ptt,
		};
		rig = ardop_rigctl_tcp_open(rigctl_port, &ro);
		if (!rig) {
			if (mb)
				ardop_backend_ma_close(mb);
			ardop_ptt_close(ptt);
			ardop_backend_tci_close(tb);
			return 1;
		}
	}

	static struct app app;
	app.ops = &ops;
	app.trace = trace;
	if (host_port != 0) {
		app.host = ardop_host_tcp_open(host_port);
		if (!app.host) {
			fprintf(stderr, "host: failed to open port %u\n",
				(unsigned)host_port);
			return 1;
		}
		ardop_host_tcp_observe(app.host, app_host_watch, &app);
	}
	/* Default the telemetry port to host_port + 2, clear of the command and
	 * data ports (PORT and PORT + 1). */
	if (want_tlm) {
		if (tlm_port == 0) {
			if (host_port == 0) {
				fprintf(stderr, "--telemetry needs a port when "
					"--host is not given\n");
				return 2;
			}
			tlm_port = (uint16_t)(host_port + 2);
		}
		app.tlm = ardop_telemetry_tcp_open(tlm_port);
		if (!app.tlm) {
			fprintf(stderr, "telemetry: failed to open port %u\n",
				(unsigned)tlm_port);
			return 1;
		}
		ardop_telemetry_tcp_attach(app.tlm, &rt);
	}
	if (capture_path) {
		app.capture = ardop_capture_open(capture_path);
		if (!app.capture) {
			fprintf(stderr, "capture: cannot open %s\n",
				capture_path);
			return 1;
		}
		ardop_runtime_set_capture(&rt, app.capture);
	}
	if (record_path) {
		app.rec = ardop_wav_writer_open(record_path);
		if (!app.rec) {
			fprintf(stderr, "record: cannot open %s\n", record_path);
			return 1;
		}
	}
	ardop_runtime_observe(&rt, app_observe, &app);

	if (send_id) {
		ardop_host_cmd id = {0};
		id.kind = ARDOP_CMD_SEND_ID;
		ardop_runtime_host(&rt, &id, 0);
	}

	/* The driver loop, interleaved with servicing the host command channel
	 * (which runs ardop_host_command against the runtime between audio
	 * blocks). Equivalent to ardop_loop_run when there is no host server. */
	ardop_loop lp;
	ardop_loop_init(&lp, &rt, &ops);
	lp.rec = app.rec;
	if (mb)
		lp.block = ardop_backend_ma_block(mb);
	if (tb)
		lp.block = ardop_backend_tci_block(tb);

	/* Edge detector for the host client's presence -- see the ABORT injection
	 * below. */
	bool host_was_connected = false;

	while (!ardop_stop_requested()
	       && !(ops.should_stop && ops.should_stop(ops.ctx))) {
		if (app.host) {
			ardop_host_tcp_service(app.host, &rt, lp.t);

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
			bool host_connected =
				ardop_host_tcp_client_connected(app.host);
			if (host_was_connected && !host_connected
			    && rt.link.state == ARDOP_LINK_ISS_CON_REQ) {
				ardop_host_cmd abort_cmd = {
					.kind = ARDOP_CMD_ABORT};
				ardop_runtime_host(&rt, &abort_cmd, lp.t);
			}
			host_was_connected = host_connected;
		}
		ardop_telemetry_tcp_service(app.tlm, &rt);
		ardop_rigctl_tcp_service(rig);
		tune_if_held(&tune);
		ardop_loop_step(&lp);

		/*
		 * Device faults are polled here rather than signalled through
		 * ardop_platform_ops, because the reaction is policy and
		 * loop.c must hold none. A modem that believes it is
		 * transmitting into a device that has gone away must not keep
		 * feeding the link.
		 */
		ardop_fault f = mb ? ardop_backend_ma_fault(mb)
			      : tb ? ardop_backend_tci_fault(tb)
				   : ARDOP_FAULT_NONE;
		if (f == ARDOP_FAULT_NONE)
			f = ardop_ptt_fault(ptt);
		if (f != ARDOP_FAULT_NONE) {
			fprintf(stderr, "\nfault: %s -- aborting the session "
				"and unkeying\n", ardop_fault_str(f));
			ardop_host_cmd disc = {.kind = ARDOP_CMD_DISCONNECT};
			ardop_runtime_host(&rt, &disc, lp.t);
			if (ops.set_ptt)
				ops.set_ptt(ops.ctx, false);
			ardop_host_tcp_notify(app.host, "FAULT device lost");
			break;
		}
	}

	if (app.host)
		ardop_host_tcp_close(app.host);
	ardop_telemetry_tcp_close(app.tlm);
	ardop_capture_close(app.capture);
	ardop_wav_writer_close(app.rec);
	ardop_rigctl_tcp_close(rig);
	ardop_backend_tci_close(tb);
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
	if (mb && ardop_backend_ma_fault(mb) == ARDOP_FAULT_NONE)
		ardop_backend_ma_close(mb);
	/* After the backends: unkeying must outlive the device that keyed. */
	ardop_ptt_close(ptt);
	fprintf(stderr, "stopped.\n");
	return 0;
}
