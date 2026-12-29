/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QJsonObject>
#include <QMessageBox>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include "gateways.h"
#include "mapwindow.h"
#include "patclient.h"
#include "promptdialog.h"
#include "radiopanel.h"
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
	struct Tried { Gateway gateway; bool busy; };
	bool trying = false;
	QList<Gateway> queue;
	QList<Tried> tried;          /**< Before the one being called now. */
	int called = 0, total = 0;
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
	bool idle() const { return m_s.idle(); }
	bool canConnect() const { return m_modemUp && m_pat->ready(); }
	bool modemUp() const { return m_modemUp; }
	void setModemUp(bool up) { m_modemUp = up; }
	/** Where the dial is, to put it back after trying several gateways. */
	void setFrequency(quint64 hz) { m_hz = hz; }

	/** Calls @p g, and others after it if the settings say so. */
	void start(const Gateway &g);
	void startInternet();
	void stop();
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
	bool tryNext(bool noAnswer);
	void tuneAndCall();
	void endTrying();
	void settle(bool on);
	void setPrompt(const QString &id);
	void finish();
	void sessionOver(bool ok, const QByteArray &why);
	MapWindow::Result howItWent(bool noAnswer) const;
	QString mailMoved() const;
	QString failureReason(const QByteArray &why) const;
	void explainFailure(bool noAnswer, bool triedAll, const QString &reason);
	void sayNoneAnswered(QMessageBox *b) const;
	void openWithOutbox(QMessageBox *b, const QString &reason);

	void connectTimers();
	void onStatus(bool connected, const QString &remote, bool listening);
	void onCall(const QString &from);
	void incomingOver();
	void onProgress(const QJsonObject &p);
	void onPatLog(const QString &l);
	void onPrompt(const QJsonObject &p);
	void onPromptGone(const QString &id);

	const Settings &m_settings;
	GatewayLog *m_log;
	Station *m_station;
	PatClient *m_pat;
	QWidget *m_window;
	SessionState m_s;
	bool m_modemUp = false;
	quint64 m_hz = 0;
	quint64 m_run = 0;           /* Tells an answer for this call from one for an earlier call. */

	QString m_lastLog;
	QString m_farEnd;            /* Why the far end gave up, in its words. */
	qint64 m_eventsAt = 0;       /* Pat's record of sessions, when this one began. */
	QString m_sentTitle, m_receivedTitle;   /* The last ones. */
	QString m_promptId;
	QPointer<PromptDialog> m_prompt;

	int m_received = 0;          /* From a station that called here. */
	QString m_calledAt;

	bool m_busySkip = false;
	int m_busy = 0, m_closed = 0;   /* How many were skipped, and why. */
	quint64 m_homeHz = 0;        /* Where the dial was before. */
	QTimer m_settle, m_busyWait;
};
