/* SPDX-License-Identifier: MIT */
#include "shell/runtime.h"

#include <math.h>
#include <string.h>

#include "codec/frame.h"
#include "link/session.h"

/**
 * @file runtime.c
 * @brief The main-loop body: analysis/10 §7 without device I/O.
 */

/** Actions one link step can emit (one frame + a handful of host/timer/ptt). */
#define MAX_ACTIONS 8
/** Events one demod push can emit. */
#define MAX_EVENTS 8

/* Fan one observation out to every registered observer, and refresh the
 * telemetry status mirror. Mirroring here rather than at each state-change site
 * is deliberate: every observable change passes through this one function, so a
 * new event kind cannot forget to update a display. The record is 17 bytes and
 * the sink drops on backpressure, so the redundancy is free. */
static void capture_observation(ardop_runtime *rt, const ardop_obs *o);

static void emit(ardop_runtime *rt, const ardop_obs *o)
{
	for (int i = 0; i < rt->n_observers; i++)
		rt->observers[i].fn(rt->observers[i].ctx, o);
	ardop_runtime_telemetry_status(rt);
	capture_observation(rt, o);
}

/*
 * Every ardop_obs kind capture.h models, in the one place every observation
 * already passes through -- adding a new kind later is a switch arm here, not
 * a new call site. RX_FRAME/RX_FRAME_BAD/TX_FRAME are excluded: their payload
 * bytes only exist at capture_frame()'s three call sites below, not on
 * ardop_obs. MODE (redundant with frame-type changes already in the frame
 * log), BUFFER (TX-queue bookkeeping), and DEVICE/OWNER/GUEST (local
 * TNC-client/host-side infra, not the RF session) are deliberately not
 * modelled by capture.h.
 */
static void capture_observation(ardop_runtime *rt, const ardop_obs *o)
{
	if (!rt->capture)
		return;

	switch (o->kind) {
	case ARDOP_OBS_LEADER:
		ardop_capture_write_leader(rt->capture, o->offset_hz,
					   (int16_t)o->sn);
		break;
	case ARDOP_OBS_STATE:
		ardop_capture_write_state(rt->capture, (uint8_t)o->state,
					  o->remote);
		break;
	case ARDOP_OBS_PTT:
		ardop_capture_write_ptt(rt->capture, o->key);
		break;
	case ARDOP_OBS_BANDWIDTH:
		ardop_capture_write_bandwidth(rt->capture,
					      (uint16_t)o->bandwidth);
		break;
	case ARDOP_OBS_BUSY:
		ardop_capture_write_busy(rt->capture, o->busy);
		break;
	case ARDOP_OBS_RX_DATA:
		ardop_capture_write_rx_data(rt->capture, o->tag, o->data,
					    o->data_len);
		break;
	case ARDOP_OBS_HOST_MSG:
		ardop_capture_write_host_msg(rt->capture, o->text);
		break;
	default:
		break;
	}
}

/* Write one frame to the capture sink, if attached. Payload is NULL/0 for a
 * bad frame: demodulate.h documents ev->data as valid only for
 * FRAME_DECODED, so a failed decode is recorded with no payload rather than
 * whatever the demod buffer still happens to hold. */
static void capture_frame(ardop_runtime *rt, uint8_t frame_type,
			  ardop_capture_kind kind, int16_t quality, int16_t sn,
			  const uint8_t *payload, size_t payload_len)
{
	if (!rt->capture)
		return;
	uint16_t n = payload_len > 0xFFFFu ? 0xFFFFu : (uint16_t)payload_len;
	ardop_capture_write_frame(rt->capture, kind, frame_type, quality, sn,
				  (uint16_t)rt->link.session_bw, payload, n);
}

/* Emit the changes in the link's observable state since the last check. Called
 * after every step, so a state/mode/bandwidth/buffer change surfaces exactly
 * once regardless of which input caused it. */
static void emit_state_diffs(ardop_runtime *rt)
{
	const ardop_link *l = &rt->link;

	if (l->state != rt->last_state) {
		rt->last_state = l->state;
		emit(rt, &(ardop_obs){.kind = ARDOP_OBS_STATE, .state = l->state,
				      .remote = l->remote.str});
	}
	if (l->mode != rt->last_mode) {
		rt->last_mode = l->mode;
		emit(rt, &(ardop_obs){.kind = ARDOP_OBS_MODE, .mode = l->mode});
	}
	if (l->session_bw != rt->last_bw) {
		rt->last_bw = l->session_bw;
		emit(rt, &(ardop_obs){.kind = ARDOP_OBS_BANDWIDTH,
				      .bandwidth = l->session_bw});
	}
	if (l->tx_len != rt->last_buffer) {
		rt->last_buffer = l->tx_len;
		emit(rt, &(ardop_obs){.kind = ARDOP_OBS_BUFFER,
				      .buffer_len = l->tx_len});
	}
}

/*
 * One record per frame observed, for the session history (analysis/16 §10).
 *
 * Gated on the sink like the spectrum and the constellation, so a headless
 * ardopb pays nothing. Called from beside observations that already fire, so no
 * new traversal and nothing new computed on the audio path -- every figure here
 * is one the runtime already had in hand.
 */
static void emit_frame_record(ardop_runtime *rt, uint8_t frame_type,
			      ardop_tlm_dir dir, int16_t quality, int16_t sn)
{
	if (rt->tlm_fn == NULL)
		return;

	rt->tlm_fn(rt->tlm_ctx,
		   &(ardop_telemetry){.kind = ARDOP_TLM_FRAME,
				      .frame_at = rt->now,
				      .frame_type = frame_type,
				      .frame_dir = (uint8_t)dir,
				      .quality = quality,
				      .sn = sn});
}

/* Begin modulating a frame to transmit, keying PTT. */
static void start_tx(ardop_runtime *rt, uint8_t frame_type,
		     const uint8_t *encoded, size_t len, uint16_t leader_ms)
{
	ardop_mod_init(&rt->mod, rt->drive_level);
	if (!ardop_mod_begin(&rt->mod, frame_type, encoded, len, leader_ms,
			     rt->tx_samples, ARDOP_MOD_MAX_SAMPLES))
		return;   /* unsupported/oversized frame: drop it. */
	rt->tx_active = true;
	emit(rt, &(ardop_obs){.kind = ARDOP_OBS_TX_FRAME,
			      .frame_type = frame_type});
	/* Quality and S/N are receive figures; a transmitted frame has neither,
	 * and -1 says so rather than reporting somebody else's. */
	emit_frame_record(rt, frame_type, ARDOP_TLM_DIR_TX, -1, -1);
	capture_frame(rt, frame_type, ARDOP_CAPTURE_FRAME_TX, -1, -1, encoded,
		     len);
	if (!rt->ptt_keyed) {
		rt->ptt_keyed = true;
		emit(rt, &(ardop_obs){.kind = ARDOP_OBS_PTT, .key = true});
	}
}

/* Turn one link action into an effect. */
static void perform(ardop_runtime *rt, const ardop_action *a)
{
	switch (a->kind) {
	case ARDOP_ACT_SEND_FRAME:
		start_tx(rt, a->frame_type, a->data, a->data_len, a->leader_ms);
		break;
	case ARDOP_ACT_NOTIFY_HOST:
		emit(rt, &(ardop_obs){.kind = ARDOP_OBS_HOST_MSG,
				      .text = (const char *)a->data});
		break;
	case ARDOP_ACT_DELIVER_DATA:
		emit(rt, &(ardop_obs){
			.kind = ARDOP_OBS_RX_DATA,
			.tag = rt->link.mode == ARDOP_MODE_FEC ? "FEC" : "ARQ",
			.data = a->data, .data_len = a->data_len});
		break;
	case ARDOP_ACT_SET_TIMER:
		/* The link re-checks its own deadlines on every NONE step, so
		 * the shell need only keep calling ardop_runtime_timer; the
		 * deadline is a scheduling hint a real platform would use to
		 * pace its wakeups. Nothing to do here. */
		break;
	}
}

/* Tell the demodulator whose frames are ours, as the original's globals did.
 * Without it a station that is idle, or in a session, takes the frames of any
 * other pair on the frequency for its own: it answered their DISC with an END. */
static void sync_frametype_ctx(ardop_runtime *rt)
{
	const ardop_link *l = &rt->link;
	ardop_frametype_decode_ctx *c = &rt->demod.ft_ctx;

	c->rxo = l->mode != ARDOP_MODE_ARQ || l->state == ARDOP_LINK_FEC_SEND;
	c->pending = l->state == ARDOP_LINK_ISS_CON_REQ
		     || l->state == ARDOP_LINK_IRS_CON_ACK;
	c->arq_connected = l->state != ARDOP_LINK_DISC && !c->pending;
	c->sending = l->state == ARDOP_LINK_ISS_CON_ACK
		     || l->state == ARDOP_LINK_ISS
		     || l->state == ARDOP_LINK_IDLE;
	c->receiving = l->state == ARDOP_LINK_IRS_DATA
		       || l->state == ARDOP_LINK_IRS_FROM_ISS;
	c->session_id = l->state == ARDOP_LINK_DISC ? 0xFF : l->session_id;
	c->last_arq_session_id = l->last_session_id;
}

/* Step the link with one input, perform every resulting action, then surface
 * any state change. */
static void step_and_perform(ardop_runtime *rt, const ardop_link_input *in,
			     uint64_t now)
{
	ardop_action acts[MAX_ACTIONS];
	ardop_link_state was = rt->link.state;
	size_t na = ardop_link_step(&rt->link, in, now, acts, MAX_ACTIONS);
	/* A repeated frame type means a repeated frame only within one turn of
	 * one session. Each carrier is checked by itself, so carriers saved from
	 * one and completed in the next would be delivered as good data. */
	if ((was == ARDOP_LINK_DISC) != (rt->link.state == ARDOP_LINK_DISC)
	    || (was != ARDOP_LINK_IRS_FROM_ISS
		&& rt->link.state == ARDOP_LINK_IRS_FROM_ISS))
		ardop_demod_memarq_reset(&rt->demod);
	for (size_t i = 0; i < na; i++)
		perform(rt, &acts[i]);
	sync_frametype_ctx(rt);
	emit_state_diffs(rt);
}

void ardop_runtime_observe(ardop_runtime *rt, ardop_observer_fn fn, void *ctx)
{
	if (rt->n_observers >= ARDOP_MAX_OBSERVERS)
		return;
	rt->observers[rt->n_observers].fn = fn;
	rt->observers[rt->n_observers].ctx = ctx;
	rt->n_observers++;
}

void ardop_runtime_set_telemetry(ardop_runtime *rt, ardop_telemetry_fn fn,
				 void *ctx)
{
	rt->tlm_fn = fn;
	rt->tlm_ctx = ctx;
	rt->tlm_accum_len = 0;
}

void ardop_runtime_set_capture(ardop_runtime *rt, ardop_capture *cap)
{
	rt->capture = cap;
}

void ardop_runtime_telemetry_status(ardop_runtime *rt)
{
	if (rt->tlm_fn == NULL)
		return;

	rt->tlm_fn(rt->tlm_ctx,
		   &(ardop_telemetry){
			   .kind = ARDOP_TLM_STATUS,
			   .state = (uint8_t)rt->link.state,
			   .mode = (uint8_t)rt->link.mode,
			   .busy = rt->busy_state,
			   .ptt = rt->ptt_keyed,
			   .sn = rt->last_sn,
			   .quality = rt->last_quality,
			   .bandwidth = (int16_t)rt->link.session_bw,
			   .buffer_len = (uint32_t)rt->link.tx_len});
}

void ardop_runtime_telemetry_audio(ardop_runtime *rt, const int16_t *samples,
				   size_t n)
{
	if (rt->tlm_fn == NULL || n == 0)
		return;

	/* Sum of squares in double: n is a block (1200), each square up to
	 * 2^30, so a float accumulator would start shedding low bits. */
	double sumsq = 0.0;
	int32_t peak = 0;

	for (size_t i = 0; i < n; i++) {
		int32_t v = samples[i];
		sumsq += (double)v * (double)v;
		if (v < 0)
			v = -v;
		if (v > peak)
			peak = v;
	}

	const float full = 32768.0f;
	rt->tlm_fn(rt->tlm_ctx,
		   &(ardop_telemetry){
			   .kind = ARDOP_TLM_AUDIO,
			   .rms = (float)(sqrt(sumsq / (double)n)) / full,
			   .peak = (float)peak / full});
}

bool ardop_runtime_init(ardop_runtime *rt, const int *rslens, int n_rs)
{
	memset(rt, 0, sizeof(*rt));

	if (!ardop_rs_init(&rt->rs, rslens, n_rs))
		return false;

	ardop_link_init(&rt->link);
	rt->link.rs = &rt->rs;
	rt->link.tx_data = rt->tx_queue;
	rt->link.tx_cap = sizeof(rt->tx_queue);

	ardop_demod_init(&rt->demod, 100, 5);
	rt->demod.rs = &rt->rs;
	for (int b = 0; b < 256; b++)
		if (ardop_frame_spec_for((uint8_t)b))
			rt->valid_types[rt->valid_len++] = (uint8_t)b;
	rt->demod.ft_ctx.valid_types = rt->valid_types;
	rt->demod.ft_ctx.valid_len = rt->valid_len;
	sync_frametype_ctx(rt);

	ardop_busy_window(rt->busy_window);
	ardop_spectrum_window(rt->tlm_window);
	ardop_busy_clear(&rt->busy, 0);
	rt->drive_level = 100;   /* as in ardopcf */
	rt->busy_det = 5;   /* the inherited default sensitivity. */

	/* The state-diff baseline matches the freshly-initialised link, so the
	 * first real change is what surfaces (not the initial values). */
	rt->last_state = rt->link.state;
	rt->last_mode = rt->link.mode;
	rt->last_bw = rt->link.session_bw;
	rt->last_buffer = rt->link.tx_len;

	return true;
}

/* Map the link's ARQ bandwidth setting to the busy detector's Hz + enum. The
 * low two bits of the setting select the width (200/500/1000/2000), FORCED and
 * MAX sharing a width. */
static void busy_bandwidth(const ardop_link *l, int *hz, ardop_bandwidth *bw)
{
	static const int kHz[4] = {200, 500, 1000, 2000};
	static const ardop_bandwidth kBw[4] = {ARDOP_BW_200, ARDOP_BW_500,
					       ARDOP_BW_1000, ARDOP_BW_2000};
	int idx = (int)l->bw_setting & 3;
	*hz = kHz[idx];
	*bw = kBw[idx];
}

static void set_busy(ardop_runtime *rt, bool busy)
{
	if (busy == rt->busy_state)
		return;
	rt->busy_state = busy;
	emit(rt, &(ardop_obs){.kind = ARDOP_OBS_BUSY, .busy = busy});
}

/* A frame came in, readable or not. If it left us idle it was somebody else's,
 * so the channel is in use, however weak the signal. Not while our closing ID is
 * due: what is heard then is the end of our own session, and the ID would wait
 * for it. */
static void frame_makes_busy(ardop_runtime *rt, uint64_t now_samples)
{
	if (rt->link.state != ARDOP_LINK_DISC || rt->link.final_id_deadline
	    || rt->busy_det == 0)
		return;
	ardop_busy_heard(&rt->busy, (uint32_t)(now_samples / 12));
	set_busy(rt, true);
}

/* Accumulate captured samples into 1024-sample windows and, while idle, run the
 * busy detector on each; emit ARDOP_OBS_BUSY when the state changes. Busy is a
 * DISC-state signal (the original only checks it while looking for a leader).
 *
 * Deliberately untouched by telemetry: busy gates transmission, so a display
 * must not be able to perturb it. The waterfall runs its own accumulator
 * (feed_spectrum) at the cost of one extra FFT per 1024 samples while idle,
 * which buys the guarantee that attaching a GUI cannot change what goes on the
 * air. */
static void feed_busy(ardop_runtime *rt, const int16_t *samples, size_t n,
		      uint64_t now_samples)
{
	if (rt->link.state != ARDOP_LINK_DISC)
		return;

	size_t off = 0;
	while (off < n) {
		size_t room = ARDOP_BUSY_WINDOW - rt->busy_accum_len;
		size_t take = (n - off < room) ? (n - off) : room;
		memcpy(rt->busy_accum + rt->busy_accum_len, samples + off,
		       take * sizeof(int16_t));
		rt->busy_accum_len += take;
		off += take;
		if (rt->busy_accum_len < ARDOP_BUSY_WINDOW)
			break;

		rt->busy_accum_len = 0;
		int hz;
		ardop_bandwidth bw;
		busy_bandwidth(&rt->link, &hz, &bw);
		set_busy(rt, ardop_busy_analyze(&rt->busy, rt->busy_window,
						rt->busy_accum, hz, bw,
						rt->demod.tuning_range,
						rt->busy_det,
						(uint32_t)(now_samples / 12)));
	}
}

/* The waterfall's own spectrum: a row per 1024 samples like the busy detector,
 * but finer (see spectrum.h) and ungated by link state, because a waterfall that goes blank for
 * the length of a session is blank exactly when there is something to see. Runs
 * only when a telemetry sink is registered, so a headless daemon pays nothing. */
static void feed_spectrum(ardop_runtime *rt, const int16_t *samples, size_t n)
{
	if (rt->tlm_fn == NULL)
		return;

	size_t off = 0;
	while (off < n) {
		size_t room = ARDOP_SPECTRUM_WINDOW - rt->tlm_accum_len;
		size_t take = (n - off < room) ? (n - off) : room;
		memcpy(rt->tlm_accum + rt->tlm_accum_len, samples + off,
		       take * sizeof(int16_t));
		rt->tlm_accum_len += take;
		off += take;
		if (rt->tlm_accum_len < ARDOP_SPECTRUM_WINDOW)
			break;

		ardop_spectrum(rt->tlm_window, rt->tlm_accum, rt->tlm_mag);
		/* The next row starts with the newer part of this one. */
		rt->tlm_accum_len = ARDOP_SPECTRUM_WINDOW - ARDOP_SPECTRUM_STEP;
		memmove(rt->tlm_accum, rt->tlm_accum + ARDOP_SPECTRUM_STEP,
			rt->tlm_accum_len * sizeof(int16_t));
		rt->tlm_fn(rt->tlm_ctx,
			   &(ardop_telemetry){.kind = ARDOP_TLM_SPECTRUM,
					      .mag = rt->tlm_mag});
	}
}

/* Tones a 4FSK symbol is scored against; frame_tone_mags holds four per
 * symbol (ARDOP_4FSK_CHAR_TONE_MAGS is 16 = four symbols x four tones). */
#define FSK_TONES 4

/* Take every so many points, so that total of them make at most
 * ARDOP_TLM_MAX_POINTS. */
static int point_stride(long total)
{
	int stride = 1;
	while (total / stride > ARDOP_TLM_MAX_POINTS)
		stride++;
	return stride;
}

/* Send the n points gathered in tlm_phase and tlm_pmag. */
static void send_points(ardop_runtime *rt, uint8_t frame_type, uint16_t n,
			int16_t threshold)
{
	rt->tlm_fn(rt->tlm_ctx,
		   &(ardop_telemetry){.kind = ARDOP_TLM_CONSTELLATION,
				      .frame_type = frame_type,
				      .modulation = (uint8_t)rt->demod.frame_mod,
				      .n_points = n,
				      .mag_threshold = threshold,
				      .phase_mrad = rt->tlm_phase,
				      .point_mag = rt->tlm_pmag});
}

/* The strongest tone of a symbol, and its margin over the runner-up as per mille
 * of itself. */
static int best_tone(const int32_t t[FSK_TONES], int *margin)
{
	int best = 0;
	for (int k = 1; k < FSK_TONES; k++)
		if (t[k] > t[best])
			best = k;
	int32_t second = 0;
	for (int k = 0; k < FSK_TONES; k++)
		if (k != best && t[k] > second)
			second = t[k];

	*margin = 0;
	if (t[best] > 0)
		*margin = (int)(((int64_t)(t[best] - second) * 1000) / t[best]);
	return best;
}

/*
 * 4FSK decides on tone magnitude, not phase, so there is no I/Q plane to
 * plot. Send what it does decide on instead: for each symbol the winning
 * tone and the margin over the runner-up, as per mille of the winner.
 * Per mille rather than raw units so a display shows confidence without
 * having to know the audio gain.
 */
static uint16_t gather_fsk(ardop_runtime *rt)
{
	const ardop_demod *d = &rt->demod;
	int symbols = d->tone_mags_len / FSK_TONES;
	int stride = point_stride(symbols);

	uint16_t n = 0;
	for (int s = 0; s < symbols && n < ARDOP_TLM_MAX_POINTS; s += stride) {
		int margin;
		rt->tlm_phase[n] = (int16_t)best_tone(
			&d->frame_tone_mags[s * FSK_TONES], &margin);
		rt->tlm_pmag[n] = (int16_t)margin;
		n++;
	}
	return n;
}

static uint16_t gather_psk(ardop_runtime *rt, int carriers)
{
	const ardop_demod *d = &rt->demod;
	int per_carrier = d->phases_len;
	if (per_carrier > ARDOP_DEMOD_MAX_PSK_SYMBOLS)
		per_carrier = ARDOP_DEMOD_MAX_PSK_SYMBOLS;
	int stride = point_stride((long)carriers * per_carrier);

	uint16_t n = 0;
	for (int c = 0; c < carriers && n < ARDOP_TLM_MAX_POINTS; c++) {
		for (int s = 0; s < per_carrier && n < ARDOP_TLM_MAX_POINTS;
		     s += stride) {
			rt->tlm_phase[n] = d->phases[c][s];
			rt->tlm_pmag[n] = d->mags[c][s];
			n++;
		}
	}
	return n;
}

/*
 * Gather one frame's demodulated symbols as a constellation snapshot.
 *
 * phases[]/mags[] are exactly what ardop_decode_psk_char slices into bits, so
 * this shows where the decoder's decisions are actually landing rather than a
 * re-derived approximation. Subsampled with a stride to ARDOP_TLM_MAX_POINTS: a
 * scatter plot saturates well before the 8x520 the demodulator can hold.
 */
static void emit_constellation(ardop_runtime *rt, uint8_t frame_type)
{
	const ardop_demod *d = &rt->demod;

	if (rt->tlm_fn == NULL)
		return;

	if (d->frame_mod == ARDOP_MOD_4FSK) {
		send_points(rt, frame_type, gather_fsk(rt), 0);
		return;
	}

	/* A control frame or an empty frame has nothing to plot. Say so with an
	 * empty snapshot rather than silence, which a display would read as
	 * "the previous frame still stands". */
	if (d->phases_len <= 0) {
		send_points(rt, frame_type, 0, 0);
		return;
	}

	int carriers = d->frame_num_car;
	if (carriers < 1)
		carriers = 1;
	if (carriers > ARDOP_DEMOD_MAX_CARRIERS)
		carriers = ARDOP_DEMOD_MAX_CARRIERS;

	/* 16QAM's fourth bit comes from an adaptive per-carrier magnitude
	 * threshold, so the ring a display draws has to be the decoder's own
	 * value, not a fixed fraction of the plot. Average it over the frame's
	 * carriers: the points are plotted together, so one ring is drawn. */
	int16_t threshold = 0;
	if (d->frame_mod == ARDOP_MOD_16QAM) {
		long sum = 0;
		for (int c = 0; c < carriers; c++)
			sum += d->car_mag_threshold[c];
		threshold = (int16_t)(sum / carriers);
	}
	send_points(rt, frame_type, gather_psk(rt, carriers), threshold);
}

/* Report who is on the frequency: the callsigns in a call, a ping or an ID, or
 * only the session of a frame inside one. A display matches the two up. */
static void emit_heard(ardop_runtime *rt, const ardop_event *ev, uint8_t session)
{
	if (rt->tlm_fn == NULL)
		return;

	ardop_stationid from = {0}, to = {0};
	const uint8_t t = ev->frame_type;
	if (session == 0xFF) {
		const bool call = t >= ARDOP_FT_CON_REQ_MIN && t <= ARDOP_FT_CON_REQ_MAX;
		if (!call && t != ARDOP_FT_PING && t != ARDOP_FT_ID)
			return;
		if (ev->data_len < 2 * (int)ARDOP_PACKED6_SIZE
		    || ardop_stationid_from_bytes(ev->data, &from) != ARDOP_STATIONID_OK)
			return;
		/* An ID carries a grid square where the others name a station. */
		if (t != ARDOP_FT_ID
		    && ardop_stationid_from_bytes(ev->data + ARDOP_PACKED6_SIZE, &to)
			       != ARDOP_STATIONID_OK)
			return;
		if (call)
			session = ardop_session_id(from.str, to.str);
	}
	rt->tlm_fn(rt->tlm_ctx, &(ardop_telemetry){.kind = ARDOP_TLM_HEARD,
						   .frame_type = t,
						   .session = session,
						   .sn = rt->last_sn,
						   .from = from.str,
						   .to = to.str});
}

void ardop_runtime_rx(ardop_runtime *rt, const int16_t *samples, size_t n,
		      uint64_t now_samples)
{
	rt->now = now_samples;
	sync_frametype_ctx(rt);   /* The host may have changed the mode. */
	feed_busy(rt, samples, n, now_samples);
	feed_spectrum(rt, samples, n);
	ardop_event events[MAX_EVENTS];
	size_t ne = ardop_demod_push(&rt->demod, samples, n, now_samples,
				     events, MAX_EVENTS);
	for (size_t e = 0; e < ne; e++) {
		const ardop_event *ev = &events[e];
		if (ev->kind == ARDOP_EV_LEADER_DETECTED) {
			/* S/N is measured once, on the leader, and reported on
			 * this event only -- the frame event that follows
			 * carries quality, not S/N. Latch it here so the frame
			 * it belongs to can report it. */
			rt->last_sn = (int16_t)ev->sn;

			/*
			 * And report the acquisition itself, which nothing else
			 * does. Between "heard nothing" and "decoded a frame"
			 * lies "heard a leader and never got framing", and that
			 * is the state an operator is in while tuning a station
			 * they cannot yet copy -- previously invisible.
			 *
			 * offset_hz is the whole point. The demodulator has
			 * just measured how far from 1500 Hz the signal
			 * actually sits, and the tolerance is about +/-100 Hz;
			 * an operator who can see that number tunes by it
			 * instead of guessing which way to move the dial.
			 */
			emit(rt, &(ardop_obs){.kind = ARDOP_OBS_LEADER,
					      .offset_hz = ev->offset_hz,
					      .sn = ev->sn});
			continue;   /* not a link input. */
		}

		if (ev->kind == ARDOP_EV_OVERHEARD) {
			emit_heard(rt, ev, ev->session_id);
			frame_makes_busy(rt, now_samples);
			continue;   /* Not ours: the link must not see it. */
		}

		if (ev->kind == ARDOP_EV_FRAME_DECODED) {
			if (rt->link.state == ARDOP_LINK_DISC)
				emit_heard(rt, ev, 0xFF);
			/* Latch quality before emitting, so the status mirror
			 * emit() sends carries this frame's figures. */
			rt->last_quality = (int16_t)ev->quality;
			emit(rt, &(ardop_obs){.kind = ARDOP_OBS_RX_FRAME,
					      .frame_type = ev->frame_type,
					      .quality = ev->quality,
					      .sn = rt->last_sn,
					      .weak_found = ev->weak_found,
					      .weak_read = ev->weak_read});
			emit_frame_record(rt, ev->frame_type, ARDOP_TLM_DIR_RX,
					  (int16_t)ev->quality, rt->last_sn);
			capture_frame(rt, ev->frame_type, ARDOP_CAPTURE_FRAME_RX,
				     (int16_t)ev->quality, rt->last_sn, ev->data,
				     (size_t)ev->data_len);
			/* Snapshot the symbols before the next frame overwrites
			 * phases[]/mags[]. */
			emit_constellation(rt, ev->frame_type);
		} else if (ev->kind == ARDOP_EV_FRAME_BAD) {
			emit(rt, &(ardop_obs){.kind = ARDOP_OBS_RX_FRAME_BAD,
					      .frame_type = ev->frame_type,
					      .weak_found = ev->weak_found});
			/* The S/N is still worth carrying: a frame that failed
			 * at a good S/N and one that failed at a bad one are
			 * different problems. */
			emit_frame_record(rt, ev->frame_type,
					  ARDOP_TLM_DIR_RX_FAILED, -1,
					  rt->last_sn);
			capture_frame(rt, ev->frame_type,
				     ARDOP_CAPTURE_FRAME_RX_FAILED, -1,
				     rt->last_sn, NULL, 0);
		}
		else
			continue;

		ardop_link_input in = {0};
		in.kind = ARDOP_IN_RX;
		in.as.rx = *ev;
		step_and_perform(rt, &in, now_samples);
		frame_makes_busy(rt, now_samples);
	}
}

void ardop_runtime_timer(ardop_runtime *rt, uint64_t now_samples)
{
	rt->now = now_samples;
	rt->link.channel_busy = rt->busy_state;
	ardop_link_input in = {0};
	in.kind = ARDOP_IN_NONE;
	step_and_perform(rt, &in, now_samples);
}

void ardop_runtime_host(ardop_runtime *rt, const ardop_host_cmd *cmd,
			uint64_t now_samples)
{
	rt->now = now_samples;
	ardop_link_input in = {0};
	in.kind = ARDOP_IN_HOST;
	in.as.host = *cmd;
	step_and_perform(rt, &in, now_samples);
}

size_t ardop_runtime_pull_tx(ardop_runtime *rt, int16_t *out, size_t max)
{
	if (!rt->tx_active)
		return 0;

	size_t n = ardop_mod_pull(&rt->mod, out, max);
	if (n == 0) {
		/* The frame's samples are exhausted. Tell the link the
		 * transmission is done: in a FEC broadcast this triggers the
		 * next frame (there is no ACK to drive it). If that starts a new
		 * transmission, keep PTT keyed and drain it; otherwise unkey. */
		rt->tx_active = false;
		ardop_link_input in = {0};
		in.kind = ARDOP_IN_TX_DONE;
		step_and_perform(rt, &in, rt->now);
		if (rt->tx_active)
			return ardop_runtime_pull_tx(rt, out, max);
		rt->ptt_keyed = false;
		emit(rt, &(ardop_obs){.kind = ARDOP_OBS_PTT, .key = false});
	}
	return n;
}

bool ardop_runtime_tx_active(const ardop_runtime *rt)
{
	return rt->tx_active;
}
