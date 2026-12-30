/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "sessionwords.h"

SessionWords SessionWords::of(const SessionState &s, int outbox, const QString &callsign)
{
	using P = RadioPanel::Session;
	switch (s.phase) {
	case P::Calling: return calling(s);
	case P::Connected: return connected(s);
	case P::Ending: return ending(s);
	default: return idle(s, outbox, callsign);
	}
}

SessionWords SessionWords::idle(const SessionState &s, int outbox, const QString &callsign)
{
	SessionWords w;
	w.session = tr("Not in a session");
	if (outbox == 1)
		w.note = tr("1 message waiting to send");
	else if (outbox > 1)
		w.note = tr("%1 messages waiting to send").arg(outbox);
	if (s.answering) {
		w.session = s.listening ? tr("Answering calls") : tr("Not answering calls yet");
		if (!s.lastCall.isEmpty())
			w.note = s.lastCall;
		else if (s.listening)
			w.note = tr("Answering calls to %1. Your radio will transmit when a station calls.")
					 .arg(callsign);
		else
			w.note = tr("Getting ready to answer calls\u2026");
	}
	return w;
}

SessionWords SessionWords::calling(const SessionState &s)
{
	SessionWords w;
	if (s.internet) {
		w.session = tr("Connecting to Winlink over the internet");
		w.note = w.session + tr("\u2026");
		return w;
	}
	w.session = tr("Calling %1").arg(s.gateway.call);
	w.note = s.waiting ? tr("Waiting for a clear channel\u2026")
			   : tr("Calling %1\u2026").arg(s.gateway.call);
	if (s.trying && s.total > 1)
		w.session += tr(", %1 of %2").arg(s.tried.size() + 1).arg(s.total);
	if (s.settling)
		w.note = tr("Tuning to %1\u2026").arg(s.gateway.label());
	else if (s.trying && !s.waiting)
		w.note = tr("Calling %1\u2026").arg(s.gateway.label());
	w.card = activity(s, w.note);
	return w;
}

SessionWords SessionWords::connected(const SessionState &s)
{
	SessionWords w;
	if (s.internet) {
		w.session = tr("Connected to Winlink over the internet");
		w.note = s.progress.isEmpty() ? tr("Connected to Winlink. Checking for mail\u2026") : s.progress;
		return w;
	}
	w.session = (s.incoming ? tr("%1 called and is connected") : tr("Connected to %1")).arg(s.gateway.call);
	w.note = s.progress.isEmpty() ? w.session : s.progress;
	/* Not how many were tried: beside "Connected", that bar would look
	 * like the progress of the mail. */
	w.card.headline = w.session;
	w.card.detail = s.progress;
	if (s.progress.isEmpty() && s.gateway.dialKhz > 0)
		w.card.detail = s.gateway.label();
	w.card.connected = true;
	return w;
}

SessionWords SessionWords::ending(const SessionState &s)
{
	SessionWords w;
	w.session = s.answered || s.internet ? tr("Ending the session") : tr("Stopping the call");
	if (s.skipping)
		w.session = tr("Skipping %1").arg(s.gateway.call);
	w.note = w.session + tr("\u2026");
	if (!s.internet) {
		if (!s.answered)
			w.card = activity(s, {});
		w.card.headline = w.note;
		w.card.connected = s.answered;
	}
	return w;
}

RadioPanel::Activity SessionWords::activity(const SessionState &s, const QString &detail)
{
	using A = RadioPanel::Activity;
	A a;
	if (!s.trying || s.incoming || s.total < 2) {
		a.headline = tr("Calling %1").arg(s.gateway.call);
		a.detail = detail;
		return a;
	}
	a.headline = tr("Trying gateway %1 of %2").arg(s.tried.size() + 1).arg(s.total);
	a.detail = detail;
	QStringList silent, busy, poor, skipped, all;
	for (const SessionState::Tried &t : s.tried) {
		using Outcome = SessionState::Outcome;
		a.steps << A::Tried;
		QStringList *l = &silent;
		QString how = tr("%1: no answer");
		if (t.outcome == Outcome::Busy) {
			l = &busy;
			how = tr("%1: the channel stayed busy");
		} else if (t.outcome == Outcome::LinkFailed) {
			l = &poor;
			how = tr("%1: the link didn't hold up");
		} else if (t.outcome == Outcome::Skipped) {
			l = &skipped;
			how = tr("%1: you skipped it");
		}
		l->removeAll(t.gateway.call);          /* It may have been called on two frequencies. */
		l->prepend(t.gateway.call);            /* The latest first, as a long list is cut short. */
		all << how.arg(t.gateway.label());
	}
	a.steps << A::Now;
	a.steps.append(QList<A::Step>(s.queue.size(), A::Ahead));
	QStringList about;
	if (!s.answered && !s.stopped && !s.queue.isEmpty())
		about << tr("Next is %1.").arg(s.queue.first().call);
	if (!poor.isEmpty())
		about << tr("The link didn't hold up with %1.").arg(poor.join(", "));
	if (!skipped.isEmpty())
		about << tr("You skipped %1.").arg(skipped.join(", "));
	if (!silent.isEmpty())
		about << tr("No answer from %1.").arg(silent.join(", "));
	if (!busy.isEmpty())
		about << tr("Skipped because the channel stayed busy: %1.").arg(busy.join(", "));
	a.footnote = about.join(' ');
	a.tip = all.join('\n');
	return a;
}
