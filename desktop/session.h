/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QObject>
#include <QTimer>

#include "gateways.h"
#include "mapwindow.h"
#include "patclient.h"
#include "patprompts.h"
#include "radiopanel.h"
#include "sessionreport.h"
#include "settings.h"
#include "station.h"

/** Where a call or a session stands, for whatever shows it. */
struct SessionState {
	RadioPanel::Session phase = RadioPanel::Session::None;
	Gateway gateway;
	bool internet = false;       /**< To Winlink itself, without the radio. */
	bool incoming = false;       /**< It is one that called here. */
	bool answered = false, stopped = false;
	QString progress;            /**< Of the message going through now. */

	/* Trying one gateway after another. */
	enum class Outcome { NoAnswer, Busy, LinkFailed, Skipped };
	struct Tried { Gateway gateway; Outcome outcome; };
	bool trying = false;
	QList<Gateway> queue;
	QList<Tried> tried;          /**< Before the one being called now. */
	int called = 0, total = 0;
	bool skipping = false;       /**< Ending this one to go on to the next. */
	bool settling = false;       /**< Listening on a new frequency before calling. */
	bool waiting = false;        /**< For a clear channel, or for an answer to a question. */

	/* Answering other stations. */
	bool answering = false;      /**< Turned on. */
	bool listening = false;      /**< Pat says it is. */
	QString lastCall;            /**< How the last one went. */

	bool idle() const { return phase == RadioPanel::Session::None; }
};

/**
 * Calls gateways and answers stations, by way of Pat. It goes on to the next gateway when
 * one doesn't answer, asks what Pat needs to know, and says how each session went.
 */
class Session : public QObject {
	Q_OBJECT
public:
	Session(const Settings &s, GatewayLog *log, Station *station, PatClient *pat, QWidget *window);

	const SessionState &state() const { return m_s; }
	bool canConnect() const { return m_modemUp && m_pat->ready(); }
	void setModemUp(bool up)
	{
		m_modemUp = up;
		m_freshen.stop();        /* It has just been started again, or is about to be. */
	}
	/** Where the dial is, to put it back after trying several gateways. */
	void setFrequency(quint64 hz) { m_hz = hz; }

	/** Calls @p g, and others after it if the settings say so. */
	void start(const Gateway &g);
	void startInternet();
	void stop();
	/** Leaves this gateway for the next one, whether it is still being called or has
	 *  answered. What didn't get through stays in the outbox. */
	void skip();
	bool canSkip() const;
	void setAnswering(bool on);
	/** Pat has gone, and a session that called here with it. */
	void patGone();

signals:
	void changed();
	void starting();                 /**< Someone new is about to be called. */
	void gatewaysChanged();          /**< The ones used lately. */
	void called(const Gateway &g, MapWindow::Result result);
	void callOver();                 /**< One that came from another station. */
	void over();                     /**< Nothing is going on any more. */
	/** For the strip above the mail. Empty hides it. */
	void result(const QString &text, bool done);

private:
	void begin();
	void call();
	void dial(const PatClient::Reply &done);
	void prepareToTry();
	bool tryNext(bool noAnswer, bool linkFailed);
	void tuneAndCall();
	void endTrying();
	void hangUp(bool hard);
	void settle(bool on);
	void sessionOver(bool ok, const QByteArray &why);
	void explainFailure(bool noAnswer, bool triedAll, const QString &reason);

	void onStatus(bool connected, const QString &remote, bool listening);
	void onCall(const QString &from);
	void incomingOver();

	const Settings &m_settings;
	GatewayLog *m_log;
	Station *m_station;
	PatClient *m_pat;
	QWidget *m_window;
	SessionState m_s;
	bool m_modemUp = false;
	quint64 m_hz = 0;
	quint64 m_run = 0;           /* Tells an answer for this call from one for an earlier call. */

	SessionReport m_report;
	PatPrompts *m_prompts;

	int m_received = 0;          /* From a station that called here. */
	QString m_calledAt;

	bool m_poorLink = false;     /* The modem gave up on this session. */
	bool m_busySkip = false;
	int m_busy = 0, m_closed = 0;   /* How many were skipped, and why. */
	quint64 m_homeHz = 0;        /* Where the dial was before. */
	QTimer m_settle;
	QTimer m_freshen;            /* After a packet session, once the goodbyes are sent. */
	QTimer m_hangUp;             /* Ends a call that hadn't quite begun. */
};
