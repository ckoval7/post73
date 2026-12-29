/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "session.h"

#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <cmath>

Session::Session(const Settings &s, GatewayLog *log, Station *station, PatClient *pat, QWidget *window)
	: QObject(window), m_settings(s), m_log(log), m_station(station), m_pat(pat), m_window(window)
{
	connectTimers();
	connect(m_pat, &PatClient::status, this, &Session::onStatus);
	connect(m_pat, &PatClient::newMail, this, [this] { m_received++; });
	connect(m_pat, &PatClient::progress, this, &Session::onProgress);
	connect(m_pat, &PatClient::prompt, this, &Session::onPrompt);
	connect(m_pat, &PatClient::promptGone, this, &Session::onPromptGone);
	connect(m_pat, &PatClient::logLine, this, &Session::onPatLog);
}

void Session::connectTimers()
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
	m_busyWait.setSingleShot(true);
	m_busyWait.setInterval(15000);
	connect(&m_busyWait, &QTimer::timeout, this, [this] {
		if (!m_s.trying || m_promptId.isEmpty())
			return;
		m_busySkip = true;
		m_pat->answerPrompt(m_promptId, "abort");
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

void Session::setPrompt(const QString &id)
{
	m_promptId = id;
	m_s.waiting = !id.isEmpty();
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
	if (!idle() || !m_pat->ready())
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

/* Calls the gateway. Pat tunes the radio for ARDOP, and the app for other modems. */
void Session::dial(const PatClient::Reply &done)
{
	const QString url = m_s.gateway.url(m_s.trying ? m_settings.tryCalls : 0);
	if (m_s.gateway.ardop() || m_s.gateway.dialKhz <= 0) {
		m_pat->connectTo(url, done);
		return;
	}
	const quint64 run = m_run;
	m_station->tune(quint64(std::llround(m_s.gateway.dialKhz * 1000)), [this, run, url, done](bool ok) {
		if (run != m_run)
			return;
		if (m_s.stopped)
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
		m_s.queue = gatewaysToTry(Gateway::listFromPat(list, from.modem), from, m_settings, *m_log,
					QDateTime::currentDateTime(), &m_closed);
		m_s.total = int(m_s.queue.size()) + 1;
		emit changed();
	});
}

/* After a call nobody answered. False when there is nobody left to call. */
bool Session::tryNext(bool noAnswer)
{
	if (m_busySkip)
		m_busy++;
	else if (!noAnswer)
		return false;              /* Something is wrong here, not there. */
	/* The list can be long enough for one to have closed since. */
	while (!m_s.queue.isEmpty() && !m_s.queue.first().openAt(QDateTime::currentDateTime())) {
		m_s.queue.removeFirst();
		m_closed++;
		m_s.total--;
	}
	if (m_s.queue.isEmpty() || !canConnect())
		return false;
	m_s.tried << SessionState::Tried {m_s.gateway, m_busySkip};
	m_s.gateway = m_s.queue.takeFirst();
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
	m_busyWait.stop();
	m_s.queue.clear();
	if (m_s.trying && m_homeHz)
		m_station->tune(m_homeHz);
	m_s.trying = false;
}

void Session::stop()
{
	if (idle())
		return;
	const bool again = m_s.phase == RadioPanel::Session::Ending;
	m_s.stopped = true;
	if (m_s.settling) {         /* Between two calls, so nothing to stop. */
		sessionOver(false, {});
		return;
	}
	if (!m_promptId.isEmpty())
		m_pat->answerPrompt(m_promptId, "abort");
	else
		m_pat->disconnectNow(!m_s.internet && (again || !m_s.answered));   /* Nobody to say goodbye to before an answer. */
	m_s.phase = RadioPanel::Session::Ending;
	emit changed();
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
	    && (idle()
		|| (m_s.phase == RadioPanel::Session::Calling && !m_s.internet
		    && from.compare(m_s.gateway.call, Qt::CaseInsensitive) != 0))) {
		onCall(from);
		return;
	}
	if (m_s.internet && radio)
		return;
	if (!connected || m_s.answered || idle())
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
	emit changed();
}

void Session::onProgress(const QJsonObject &p)
{
	const int total = p["bytes_total"].toInt();
	if (p["done"].toBool() || total <= 0) {
		m_s.progress.clear();
	} else {
		QString subject = p["subject"].toString();
		if (subject.isEmpty())
			subject = p["mid"].toString();
		const int percent = qBound(0, int(100.0 * p["bytes_transferred"].toInt() / total), 100);
		m_s.progress = (p["receiving"].toBool() ? tr("Receiving \u201c%1\u201d, %2%")
						     : tr("Sending \u201c%1\u201d, %2%"))
				     .arg(subject).arg(percent);
	}
	emit changed();
}

void Session::onPatLog(const QString &l)
{
	/* " QSX " is Pat putting the radio back, never the reason a call ended. */
	if (idle() || l.contains(" QSX "))
		return;
	m_lastLog = l;
	static const QRegularExpression title("(Transmitting|Receiving) \\[(.*)\\] \\[offset \\d+\\]$");
	if (const auto m = title.match(l); m.hasMatch())
		(m.captured(1) == QLatin1String("Receiving") ? m_receivedTitle : m_sentTitle) = m.captured(2);
	PatClient::followReason(l, &m_farEnd);
}

/* Each question stops waiting by itself, and onPromptGone then closes the window. */
void Session::onPrompt(const QJsonObject &p)
{
	const QString id = p["id"].toString();
	setPrompt(id);
	if (p["kind"].toString() == "busy-channel") {
		if (m_s.trying)
			m_busyWait.start();
		emit changed();       /* Shown in the panel; Stop answers it. */
		return;
	}
	auto *d = new PromptDialog(p, m_settings.callsign, m_s.incoming ? m_s.gateway.call : QString(), m_window);
	connect(d, &QDialog::finished, this, [this, id, d](int r) {
		if (id != m_promptId)
			return;        /* It stopped waiting first. */
		setPrompt({});
		if (r != QDialog::Accepted && !m_s.answered)
			m_s.stopped = true;      /* Cancelled by choice, not a failure to report. */
		m_pat->answerPrompt(id, r == QDialog::Accepted ? d->value() : QString());
	});
	m_prompt = d;
	d->open();
}

void Session::onPromptGone(const QString &id)
{
	if (id != m_promptId)
		return;
	setPrompt({});
	m_busyWait.stop();
	if (m_prompt)
		m_prompt->reject();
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
	m_busyWait.stop();
	m_s.queue.clear();
	if (!m_promptId.isEmpty()) {
		const QString id = m_promptId;
		setPrompt({});
		m_pat->answerPrompt(id, "abort");
	}
	if (m_prompt)
		m_prompt->reject();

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
	const bool cut = !m_s.stopped && !m_lastLog.contains("Disconnected.");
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
	emit callOver();
	endTrying();
	finish();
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
	m_s.progress.clear();
	m_lastLog.clear();
	m_farEnd.clear();
	m_sentTitle.clear();
	m_receivedTitle.clear();
	m_eventsAt = QFileInfo(Files::path("pat-events.json")).size();
	emit result({}, false);
}

void Session::finish()
{
	m_s.phase = RadioPanel::Session::None;
	m_s.progress.clear();
	emit over();
}

void Session::sessionOver(bool ok, const QByteArray &why)
{
	const bool stopped = m_s.stopped, answered = m_s.answered;
	const bool noAnswer = !answered && m_lastLog.contains("Unable to establish connection")
			      && !m_lastLog.contains("modem closed");
	if (noAnswer && !stopped && !m_busySkip && !m_s.internet)
		m_log->record(m_s.gateway, false);
	if (!m_s.internet)
		emit called(m_s.gateway, howItWent(noAnswer));
	if (m_s.trying && !answered && !stopped && tryNext(noAnswer))
		return;
	const bool triedAll = m_s.trying && !answered && (noAnswer || m_busySkip) && canConnect();
	if (answered && !m_s.internet)
		m_station->sessionEnded();       /* Before it is tuned back. */
	const QString with = m_s.internet ? tr("Internet mail") : m_s.gateway.call;
	endTrying();
	finish();
	emit result({}, false);
	/* The modem itself may be gone. After a session, leave it alone until it has
	 * sent its closing station ID. */
	if (!ok && !stopped && !noAnswer && !m_s.internet)
		QTimer::singleShot(answered ? Station::kIdMs : 0, this, [this] {
			if (idle())
				m_station->recheckModem();
		});
	if (ok) {
		const QString report = tr("%1, %2: %3").arg(with, QTime::currentTime().toString("HH:mm"), mailMoved());
		emit result(report, true);
		m_station->note(report);
	}
	if (!ok && !stopped)
		explainFailure(noAnswer, triedAll, failureReason(why));
}

MapWindow::Result Session::howItWent(bool noAnswer) const
{
	using R = MapWindow::Result;
	if (m_s.answered)
		return R::Connected;
	if (m_s.stopped)
		return R::Stopped;
	if (m_busySkip)
		return R::Busy;
	return noAnswer ? R::NoAnswer : R::Failed;
}

/* What went each way in the session that just ended, by Pat's own record: one JSON
 * object a line, written before it says that the session is over. */
QString Session::mailMoved() const
{
	qsizetype sent = 0, received = 0;
	QFile f(Files::path("pat-events.json"));
	if (f.open(QIODevice::ReadOnly) && f.seek(m_eventsAt <= f.size() ? m_eventsAt : 0))
		while (!f.atEnd()) {
			const QJsonObject o = QJsonDocument::fromJson(f.readLine()).object();
			if (o["what"].toString() != QLatin1String("exchange"))
				continue;
			sent += o["sent"].toArray().size();
			received += o["received"].toArray().size();
		}
	QString in = tr("No new messages.");
	if (received > 1)
		in = tr("%1 new messages arrived.").arg(received);
	else if (received == 1)
		in = m_receivedTitle.isEmpty() ? tr("1 new message arrived.")
					       : tr("\u201c%1\u201d arrived.").arg(m_receivedTitle);
	if (sent == 0)
		return in;
	QString out = tr("%1 messages were sent.").arg(sent);
	if (sent == 1)
		out = m_sentTitle.isEmpty() ? tr("1 message was sent.") : tr("\u201c%1\u201d was sent.").arg(m_sentTitle);
	return out + ' ' + in;
}

QString Session::failureReason(const QByteArray &why) const
{
	/* Pat's reason, without the time in front of it. */
	QString reason = m_lastLog;
	reason.remove(QRegularExpression("^\\d{4}/\\d\\d/\\d\\d \\d\\d:\\d\\d:\\d\\d "));
	if (reason.isEmpty())
		reason = QString::fromUtf8(why);
	if (!m_s.answered)
		return reason;
	if (!m_farEnd.isEmpty())
		return tr("The other end said: %1").arg(m_farEnd);
	if (reason.contains("connection lost"))
		return m_s.internet
			? tr("The connection was lost before the session finished. Check your internet connection and try again.")
			: tr("The radio link was lost before the session finished. This can happen when signals are weak "
			     "or fading. You can call again or try another gateway.");
	return reason;
}

void Session::explainFailure(bool noAnswer, bool triedAll, const QString &reason)
{
	auto *b = new QMessageBox(QMessageBox::Information, m_window->windowTitle(), QString(), QMessageBox::Ok, m_window);
	b->setAttribute(Qt::WA_DeleteOnClose);
	if (triedAll) {
		sayNoneAnswered(b);
	} else if (m_s.internet && !m_s.answered) {
		b->setText(tr("Couldn't reach Winlink over the internet."));
		b->setInformativeText(tr("Check your internet connection and try again.\n\n%1").arg(reason));
	} else if (noAnswer) {
		b->setText(tr("%1 didn't answer.").arg(m_s.gateway.call));
		b->setInformativeText(tr("It may be off the air, busy, or out of range on this band."));
	} else if (m_s.answered) {
		b->setText(tr("The session with %1 ended early.").arg(m_s.gateway.call));
		m_station->note(b->text() + ' ' + reason);
		openWithOutbox(b, reason);
		return;
	} else {
		b->setText(tr("Couldn't start the call to %1.").arg(m_s.gateway.call));
		b->setInformativeText(reason);
	}
	m_station->note(b->text() + ' ' + reason);
	b->open();
}

void Session::sayNoneAnswered(QMessageBox *b) const
{
	QStringList about;
	if (m_busy)
		about << tr("Skipped because the channel stayed busy: %1.").arg(m_busy);
	if (m_closed)
		about << tr("Skipped because the gateways are off the air at this hour: %1.").arg(m_closed);
	about << tr("You can change which gateways Post73 tries in File > Settings.");
	b->setText(m_s.called == 1 ? tr("%1 didn't answer. There are no other gateways to try.").arg(m_s.gateway.call)
				 : tr("None of the %1 gateways answered.").arg(m_s.called));
	b->setInformativeText(about.join(' '));
}

/* Says what is still waiting to be sent, once Pat has counted it. */
void Session::openWithOutbox(QMessageBox *b, const QString &reason)
{
	m_pat->list("out", [box = QPointer<QMessageBox>(b), reason](bool ok, const QList<MailMessage> &l) {
		if (!box)
			return;
		QString mail = tr("%1 messages are still in the outbox. Post73 will send them the next time you connect.")
				       .arg(l.size());
		if (!ok)
			mail = tr("Any messages Post73 didn't finish sending are still in the outbox.");
		else if (l.isEmpty())
			mail = tr("Your outbox is empty, so you don't have any mail waiting to go out.");
		else if (l.size() == 1)
			mail = tr("1 message is still in the outbox. Post73 will send it the next time you connect.");
		box->setInformativeText(reason + "\n\n" + mail);
		box->open();
	});
}
