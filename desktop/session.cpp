/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "session.h"

#include <QApplication>
#include <QMessageBox>
#include <cmath>

/* Of the message going through now, or nothing between two. */
static QString progressText(const QJsonObject &p)
{
	const int total = p["bytes_total"].toInt();
	if (p["done"].toBool() || total <= 0)
		return {};
	QString subject = p["subject"].toString();
	if (subject.isEmpty())
		subject = p["mid"].toString();
	const int percent = qBound(0, int(100.0 * p["bytes_transferred"].toInt() / total), 100);
	return (p["receiving"].toBool() ? Session::tr("Receiving \u201c%1\u201d, %2%")
					: Session::tr("Sending \u201c%1\u201d, %2%")).arg(subject).arg(percent);
}

Session::Session(const Settings &s, GatewayLog *log, Station *station, PatClient *pat, QWidget *window)
	: QObject(window), m_settings(s), m_log(log), m_station(station), m_pat(pat), m_window(window)
{
	m_settle.setSingleShot(true);
	m_settle.setInterval(3000);
	connect(&m_settle, &QTimer::timeout, this, [this] {
		m_s.settling = false;
		if (canConnect())
			call();
		else
			sessionOver(false, {});
	});
	/* Pat takes no notice while it tunes the radio, and then calls after all. */
	m_hangUp.setInterval(1000);
	connect(&m_hangUp, &QTimer::timeout, this, [this] {
		if (m_s.phase == RadioPanel::Session::Ending && !m_s.answered && !m_s.waiting)
			m_pat->disconnectNow(!m_settings.packet());
		else
			m_hangUp.stop();
	});
	m_freshen.setSingleShot(true);
	m_freshen.setInterval(8000);
	connect(&m_freshen, &QTimer::timeout, this, [this] {
		if (!m_s.idle() || !m_station->staleDirewolf())
			return;
		m_station->note(tr("Starting Dire Wolf again, because versions before 1.8 are slow in a second session with the same station."));
		m_station->restartDirewolf();
	});
	connect(m_pat, &PatClient::status, this, &Session::onStatus);
	connect(m_pat, &PatClient::newMail, this, [this] { m_received++; });
	connect(m_pat, &PatClient::progress, this, [this](const QJsonObject &p) {
		m_s.progress = progressText(p);
		emit changed();
	});
	connect(m_pat, &PatClient::logLine, this, [this](const QString &l) {
		if (!m_s.idle())
			m_report.add(l);
	});
	connect(m_station, &Station::poorLink, this, [this] { m_poorLink = m_s.answered && !m_s.internet; });
	m_prompts = new PatPrompts(m_pat, window);
	connect(m_pat, &PatClient::prompt, this, [this](const QJsonObject &p) {
		if (m_s.phase == RadioPanel::Session::Ending && !m_s.answered) {
			m_pat->answerPrompt(p["id"].toString(), "abort");
			return;
		}
		m_prompts->ask(p, m_settings.callsign, m_s.incoming ? m_s.gateway.call : QString(), m_s.trying);
	});
	connect(m_prompts, &PatPrompts::waiting, this, [this](bool on) { m_s.waiting = on; });
	connect(m_prompts, &PatPrompts::changed, this, &Session::changed);
	connect(m_prompts, &PatPrompts::stayedBusy, this, [this] { m_busySkip = true; });
	connect(m_prompts, &PatPrompts::declined, this, [this] {
		if (!m_s.answered)
			m_s.stopped = true;      /* Cancelled by choice, not a failure to report. */
	});
}

void Session::settle(bool on)
{
	m_s.settling = on;
	if (on)
		m_settle.start();
	else
		m_settle.stop();
}

/* --- calling ---------------------------------------------------------------- */

void Session::start(const Gateway &g)
{
	m_s.gateway = g;
	m_log->use(m_s.gateway);
	emit gatewaysChanged();
	m_s.phase = RadioPanel::Session::Calling;
	emit starting();
	m_s.answered = false;
	m_s.stopped = false;
	m_s.internet = false;
	/* A station typed in by hand was called for itself, not for its mail. */
	m_s.trying = m_settings.tryNext && m_s.gateway.km >= 0;
	if (!m_s.trying) {
		call();
		return;
	}
	prepareToTry();
	tuneAndCall();
}

/* The same mail, straight from Winlink's servers. It works without the modem and the radio. */
void Session::startInternet()
{
	if (!m_s.idle() || !m_pat->ready())
		return;
	m_s.gateway = Gateway();
	m_s.gateway.call = tr("Winlink");
	m_s.phase = RadioPanel::Session::Calling;
	emit starting();
	m_s.internet = true;
	m_s.answered = false;
	m_s.stopped = false;
	m_s.trying = false;
	m_busySkip = false;
	begin();
	emit changed();
	const quint64 run = ++m_run;
	/* The password here is the same for everyone. The account's own is asked
	 * for, and never sent as it is, once the session has started. */
	m_pat->connectTo(QStringLiteral("telnet://{mycall}:CMSTelnet@%1/wl2k").arg(m_settings.cms),
			 [this, run](bool ok, const QByteArray &why) {
				 if (run == m_run)
					 sessionOver(ok, why);
			 });
}

void Session::call()
{
	begin();
	m_busySkip = false;
	m_s.called++;
	emit changed();
	const quint64 run = ++m_run;
	dial([this, run](bool ok, const QByteArray &why) {
		if (run == m_run)
			sessionOver(ok, why);
	});
}

/* Calls the gateway. Pat tunes the radio for ARDOP, the app does for other modems, and the
 * person already has for packet. */
void Session::dial(const PatClient::Reply &done)
{
	const QString url = m_s.gateway.url(m_s.trying ? m_settings.tryCalls : 0);
	if (m_s.gateway.ardop() || m_s.gateway.packet() || m_s.gateway.dialKhz <= 0) {
		m_pat->connectTo(url, done);
		return;
	}
	const quint64 run = m_run;
	m_station->tune(quint64(std::llround(m_s.gateway.dialKhz * 1000)), [this, run, url, done](bool ok) {
		if (run != m_run)
			return;
		if (m_s.stopped || m_s.skipping)
			done(false, {});
		else if (!ok)
			done(false, tr("The radio didn't tune to %1.").arg(m_s.gateway.frequency()).toUtf8());
		else
			m_pat->connectTo(url, done);
	});
}

/* Gets the list ready while the first gateway is being called. */
void Session::prepareToTry()
{
	m_s.queue.clear();
	m_s.tried.clear();
	m_s.called = 0;
	m_s.total = 0;
	m_busy = 0;
	m_closed = 0;
	m_homeHz = m_hz;
	const Gateway from = m_s.gateway;
	m_pat->gateways(m_s.gateway.modem, false, [this, from](bool ok, const QByteArray &list) {
		if (!ok || !m_s.trying || m_s.gateway.key() != from.key())
			return;
		m_s.queue = gatewaysToTry(Gateway::listFromPat(list, m_settings), from, m_settings, *m_log,
					QDateTime::currentDateTime(), &m_closed);
		m_s.total = int(m_s.queue.size()) + 1;
		emit changed();
	});
}

/* After a call nobody answered, or a session whose link failed, or one that was skipped.
 * False when there is nobody left to call. */
bool Session::tryNext(bool noAnswer, bool linkFailed)
{
	if (m_busySkip)
		m_busy++;
	else if (!noAnswer && !linkFailed && !m_s.skipping)
		return false;              /* Something is wrong here, not there. */
	/* The list can be long enough for one to have closed since. */
	while (!m_s.queue.isEmpty() && !m_s.queue.first().openAt(QDateTime::currentDateTime())) {
		m_s.queue.removeFirst();
		m_closed++;
		m_s.total--;
	}
	if (m_s.queue.isEmpty() || !canConnect())
		return false;
	using Outcome = SessionState::Outcome;
	Outcome outcome = Outcome::NoAnswer;
	if (m_s.skipping)
		outcome = Outcome::Skipped;
	else if (linkFailed)
		outcome = Outcome::LinkFailed;
	else if (m_busySkip)
		outcome = Outcome::Busy;
	m_s.tried << SessionState::Tried {m_s.gateway, outcome};
	m_s.gateway = m_s.queue.takeFirst();
	m_s.skipping = false;
	m_s.answered = false;
	m_s.phase = RadioPanel::Session::Calling;
	tuneAndCall();
	return true;
}

/* Pat tunes the radio too, but puts it back after every call. Tuning first
 * keeps the radio from going back and forth between bands. */
void Session::tuneAndCall()
{
	if (!m_s.gateway.ardop()) {          /* dial() waits for the radio itself. */
		call();
		return;
	}
	if (m_s.gateway.dialKhz > 0)
		m_station->tune(quint64(std::llround(m_s.gateway.dialKhz * 1000)));
	settle(true);
	emit changed();
}

void Session::endTrying()
{
	settle(false);
	m_prompts->stopTimer();
	m_s.queue.clear();
	if (m_s.trying && m_homeHz)
		m_station->tune(m_homeHz);
	m_s.trying = false;
	m_s.skipping = false;
}

void Session::stop()
{
	if (m_s.idle())
		return;
	/* Stop after Skip is the first time, unless the skipped session won't end. */
	const bool again = m_s.phase == RadioPanel::Session::Ending;
	m_s.stopped = true;
	m_s.skipping = false;
	if (m_s.settling) {         /* Between two calls, so nothing to stop. */
		sessionOver(false, {});
		return;
	}
	hangUp(again);
}

void Session::hangUp(bool hard)
{
	const bool packet = m_settings.packet() && !m_s.internet;
	if (m_s.waiting)
		m_prompts->abort();
	else if (packet && hard && m_s.answered)
		m_station->restartDirewolf();      /* It would go on sending what it has for a minute or more. */
	else if (packet)
		m_pat->disconnectNow(false);       /* The other kind doesn't stop a packet call. */
	else
		m_pat->disconnectNow(!m_s.internet && (hard || !m_s.answered));   /* Nobody to say goodbye to before an answer. */
	m_s.phase = RadioPanel::Session::Ending;
	if (!m_s.answered && !m_s.waiting && !m_s.internet)
		m_hangUp.start();
	emit changed();
}

bool Session::canSkip() const
{
	return m_s.trying && !m_s.queue.isEmpty()
	       && (m_s.phase == RadioPanel::Session::Calling || m_s.phase == RadioPanel::Session::Connected);
}

void Session::skip()
{
	if (!canSkip())
		return;
	m_s.skipping = true;
	if (m_s.settling) {         /* Between two calls, so nothing to end first. */
		m_station->note(tr("Skipping %1").arg(m_s.gateway.call));
		settle(false);
		if (!tryNext(false, false))
			sessionOver(false, {});
		return;
	}
	hangUp(false);
}

/* --- what Pat says ---------------------------------------------------------- */

void Session::onStatus(bool connected, const QString &remote, bool listening)
{
	if (listening != m_s.listening) {
		m_s.listening = listening;
		emit changed();
	}
	if (m_s.incoming) {
		/* Its last log line, which says how it ended, comes a little later. */
		if (!connected)
			QTimer::singleShot(500, this, [this, run = m_run] {
				if (m_s.incoming && run == m_run)
					incomingOver();
			});
		return;
	}
	const QString from = remote.section(':', 1);
	const bool radio = !remote.startsWith("tcp:");
	if (connected && radio && m_s.answering
	    && (m_s.idle()
		|| (m_s.phase == RadioPanel::Session::Calling && !m_s.internet
		    && from.compare(m_s.gateway.call, Qt::CaseInsensitive) != 0))) {
		onCall(from);
		return;
	}
	if (m_s.internet && radio)
		return;
	if (!connected || m_s.answered || m_s.idle())
		return;
	m_s.answered = true;
	if (m_s.internet)
		m_log->connectedNow();
	else
		m_log->record(m_s.gateway, true);
	if (m_s.trying) {
		m_log->use(m_s.gateway);
		emit gatewaysChanged();
	}
	if (m_s.phase == RadioPanel::Session::Calling)
		m_s.phase = RadioPanel::Session::Connected;
	else if (m_s.phase == RadioPanel::Session::Ending && !m_s.internet)
		m_pat->disconnectNow(false);       /* It answered just as the call was being stopped. */
	emit changed();
}

/* --- answering -------------------------------------------------------------- */

void Session::setAnswering(bool on)
{
	m_s.answering = on;
	m_station->setAnswering(on);
	m_s.lastCall.clear();
}

void Session::onCall(const QString &from)
{
	/* Whatever was about to be called has to wait. The dial goes back to where
	 * it was when this is over. */
	m_run++;
	settle(false);
	m_s.queue.clear();
	m_prompts->drop();

	m_s.gateway = Gateway();
	m_s.gateway.call = from;
	m_s.incoming = true;
	m_s.answered = true;
	m_s.stopped = false;
	m_s.internet = false;
	m_received = 0;
	m_calledAt = QTime::currentTime().toString("HH:mm");
	begin();
	m_s.lastCall.clear();
	m_log->connectedNow();
	m_s.phase = RadioPanel::Session::Connected;
	QApplication::alert(m_window);
	emit changed();
}

/* Nobody may be watching, so this says how it went in the panel and not in a
 * window. */
void Session::incomingOver()
{
	const bool cut = !m_s.stopped && !m_report.disconnected();
	QString mail = tr("%1 new messages.").arg(m_received);
	if (m_received == 0)
		mail = tr("No new messages.");
	else if (m_received == 1)
		mail = tr("1 new message.");
	m_s.lastCall = tr("%1 called at %2.").arg(m_s.gateway.call, m_calledAt)
		     + ' ' + mail + (cut ? ' ' + tr("The connection dropped before the session ended.") : QString());
	m_s.incoming = false;
	emit called(m_s.gateway, MapWindow::Result::Connected);
	m_station->sessionEnded();       /* Before it is tuned back. */
	m_freshen.start();
	emit callOver();
	endTrying();
	m_s.phase = RadioPanel::Session::None;
	m_s.progress.clear();
	emit over();
}

void Session::patGone()
{
	m_s.listening = false;
	if (m_s.incoming)
		incomingOver();
}

/* --- how it went ------------------------------------------------------------ */

void Session::begin()
{
	m_poorLink = false;
	m_s.progress.clear();
	m_report.begin();
	emit result({}, false);
}

static MapWindow::Result howItWent(const SessionState &s, bool busySkip, bool noAnswer)
{
	using R = MapWindow::Result;
	if (s.answered)
		return R::Connected;
	if (s.stopped || s.skipping)
		return R::Stopped;
	if (busySkip)
		return R::Busy;
	return noAnswer ? R::NoAnswer : R::Failed;
}

void Session::sessionOver(bool ok, const QByteArray &why)
{
	const bool stopped = m_s.stopped, answered = m_s.answered;
	const bool noAnswer = !answered && m_report.noAnswer();
	const bool skipped = m_s.skipping;
	if (noAnswer && !stopped && !skipped && !m_busySkip && !m_s.internet)
		m_log->record(m_s.gateway, false);
	if (!m_s.internet)
		emit called(m_s.gateway, howItWent(m_s, m_busySkip, noAnswer));
	const bool poorLink = !ok && !stopped && !skipped && m_poorLink;
	if (poorLink)
		m_station->note(tr("Hardly any data was getting through from %1, so Post73 ended the session.").arg(m_s.gateway.call));
	const bool linkFailed = answered && !ok && !skipped && (poorLink || m_report.linkLost());
	if (m_s.trying && !stopped && (!answered || linkFailed || (skipped && !ok))) {
		if (linkFailed && !poorLink)
			m_station->note(tr("The radio link with %1 was lost.").arg(m_s.gateway.call));
		if (tryNext(noAnswer, linkFailed))
			return;
	}
	const bool triedAll = m_s.trying && canConnect() && ((!answered && (noAnswer || m_busySkip)) || skipped);
	if (answered && !m_s.internet) {
		m_station->sessionEnded();       /* Before it is tuned back. */
		m_freshen.start();
	}
	const QString with = m_s.internet ? tr("Internet mail") : m_s.gateway.call;
	endTrying();
	m_s.phase = RadioPanel::Session::None;
	m_s.progress.clear();
	emit over();
	emit result({}, false);
	/* The modem itself may be gone. After a session, leave it alone until it has
	 * sent its closing station ID. */
	if (!ok && !stopped && !noAnswer && !m_s.internet)
		QTimer::singleShot(answered ? Station::kIdMs : 0, this, [this] {
			if (m_s.idle())
				m_station->recheckModem();
		});
	if (ok) {
		const QString report = tr("%1, %2: %3").arg(with, QTime::currentTime().toString("HH:mm"), m_report.mailMoved());
		emit result(report, true);
		m_station->note(report);
	}
	if (!ok && !stopped)
		explainFailure(noAnswer, triedAll,
			       poorLink ? tr("The link was so poor that hardly any data got through, so Post73 "
					     "hung up. You can call again or try another gateway.")
					: m_report.reason(m_s, why));
}

static void sayNoneAnswered(QMessageBox *b, const SessionState &s, int skippedBusy, int skippedClosed)
{
	QStringList about, poor, skipped;
	for (const SessionState::Tried &t : s.tried) {
		if (t.outcome == SessionState::Outcome::LinkFailed)
			poor << t.gateway.call;
		else if (t.outcome == SessionState::Outcome::Skipped)
			skipped << t.gateway.call;
	}
	if (!poor.isEmpty())
		about << Session::tr("The link didn't hold up with %1.").arg(poor.join(", "));
	if (!skipped.isEmpty())
		about << Session::tr("You skipped %1.").arg(skipped.join(", "));
	if (skippedBusy)
		about << Session::tr("Skipped because the channel stayed busy: %1.").arg(skippedBusy);
	if (skippedClosed)
		about << Session::tr("Skipped because the gateways are off the air at this hour: %1.").arg(skippedClosed);
	about << Session::tr("You can change which gateways Post73 tries in File > Settings.");
	if (!poor.isEmpty() || !skipped.isEmpty())
		b->setText(Session::tr("Post73 couldn't finish a session with any of the gateways."));
	else if (s.called == 1)
		b->setText(Session::tr("%1 didn't answer. There are no other gateways to try.").arg(s.gateway.call));
	else
		b->setText(Session::tr("None of the %1 gateways answered.").arg(s.called));
	b->setInformativeText(about.join(' '));
}

/* Says what is still waiting to be sent, once Pat has counted it. */
static void openWithOutbox(PatClient *pat, QMessageBox *b, const QString &reason)
{
	pat->list("out", [box = QPointer<QMessageBox>(b), reason](bool ok, const QList<MailMessage> &l) {
		if (!box)
			return;
		QString mail = Session::tr("%1 messages are still in the outbox. Post73 will send them the next time you connect.")
				       .arg(l.size());
		if (!ok)
			mail = Session::tr("Any messages Post73 didn't finish sending are still in the outbox.");
		else if (l.isEmpty())
			mail = Session::tr("Your outbox is empty, so you don't have any mail waiting to go out.");
		else if (l.size() == 1)
			mail = Session::tr("1 message is still in the outbox. Post73 will send it the next time you connect.");
		box->setInformativeText(reason + "\n\n" + mail);
		box->open();
	});
}

void Session::explainFailure(bool noAnswer, bool triedAll, const QString &reason)
{
	auto *b = new QMessageBox(QMessageBox::Information, m_window->windowTitle(), QString(), QMessageBox::Ok, m_window);
	b->setAttribute(Qt::WA_DeleteOnClose);
	if (triedAll) {
		sayNoneAnswered(b, m_s, m_busy, m_closed);
	} else if (m_s.internet && !m_s.answered) {
		b->setText(tr("Couldn't reach Winlink over the internet."));
		b->setInformativeText(tr("Check your internet connection and try again.\n\n%1").arg(reason));
	} else if (noAnswer) {
		b->setText(tr("%1 didn't answer.").arg(m_s.gateway.call));
		b->setInformativeText(tr("It may be off the air, busy, or out of range on this band."));
	} else if (m_s.answered) {
		b->setText(tr("The session with %1 ended early.").arg(m_s.gateway.call));
		m_station->note(b->text() + ' ' + reason);
		openWithOutbox(m_pat, b, reason);
		return;
	} else {
		b->setText(tr("Couldn't start the call to %1.").arg(m_s.gateway.call));
		b->setInformativeText(reason);
	}
	m_station->note(b->text() + ' ' + reason);
	b->open();
}
