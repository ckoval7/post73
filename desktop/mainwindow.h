/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QDeadlineTimer>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QPointer>
#include <QTimer>
#include <memory>

#include "gateways.h"
#include "heard.h"
#include "livelog.h"
#include "mailactions.h"
#include "mailforms.h"
#include "mailview.h"
#include "patclient.h"
#include "radiopanel.h"
#include "resultstrip.h"
#include "session.h"
#include "settings.h"
#include "signalreport.h"
#include "station.h"
#include "stationstatus.h"
#include "telemetryclient.h"

class GatewayDialog;
class MapWindow;
class SettingsDialog;
class Updates;
class QActionGroup;
class QSplitter;

/**
 * Mail above, the radio panel below, and the menus. It brings the parts together:
 * MailView and MailActions for the mail, Session for calls, Station for the programs
 * behind them.
 */
class MainWindow : public QMainWindow {
	Q_OBJECT
public:
	MainWindow();
	~MainWindow() override;
	/** Ask for a callsign if there is none, then bring the station up. */
	void begin();

protected:
	void closeEvent(QCloseEvent *e) override;

private:
	/* Parts of the constructor. */
	void buildMenus();
	void buildMailMenus();
	void buildRadioMenu();
	void buildToolBar();
	void buildCentre();
	void connectMail();
	void connectSession();
	void connectStation();
	void connectTelemetry();

	/* Settings. */
	void editSettings(bool guided, bool modems = false);
	void useSettings(const SettingsDialog &d);
	void applySettings();
	/** Once the modem has had time to send its ID after a session. */
	void applyWhenQuiet();
	void showRadioNames();
	void fillModemMenu();
	void switchModem(Settings::Modem m);
	void reloadPat();

	/* Radio. */
	void findGateway();
	void enterGateway();
	void connectNow();
	/** For packet, asks the person to tune the radio. False if they changed their mind. */
	bool tunedByHand(const Gateway &g);
	void sessionOver();
	void onFrequency(quint64 hz);
	void onPatReady(bool ready);
	void onFrame(const FrameRecord &f);
	void setModem(bool up, const QString &why);

	void updateSession();
	void updateSignals();
	void enableActions();
	void enableMailActions();
	QString addHeard(QString *note);

	Settings m_settings;
	GatewayLog m_log;
	Station *m_station;
	PatClient *m_pat;
	TelemetryClient *m_telemetry;
	Session *m_session;
	Updates *m_updates;
	MailView *m_mail;
	MailForms *m_forms;
	MailActions *m_mailActions;
	RadioPanel *m_panel = new RadioPanel;
	std::unique_ptr<MapWindow> m_map;
	LiveLog m_live;
	QPointer<GatewayDialog> m_finder;

	QLineEdit *m_search;
	QSplitter *m_split;         /* Mail above, the radio panel below. */
	ResultStrip *m_strip = new ResultStrip;
	StationStatus *m_status;
	QMenu *m_messageMenu, *m_moveMenu, *m_modemMenu;
	QActionGroup *m_modemChoice; /* One of them at a time. */
	QAction *m_write, *m_form, *m_book;
	QAction *m_reply, *m_replyAll, *m_forward, *m_delete, *m_archive, *m_unread, *m_asNew, *m_saveAct,
		*m_printAct = nullptr, *m_addSender;
	QAction *m_connectAct, *m_stopAct, *m_skipAct, *m_findAct, *m_enterAct, *m_settingsAct, *m_guideAct, *m_internetAct,
		*m_answerAct;

	bool m_patUp = false, m_modemUp = false;
	QString m_modemWhy;         /* Why the modem isn't up. */
	quint64 m_hz = 0;
	Heard m_heard;              /* Others on this frequency. */
	SignalReport m_signal;
	QTimer m_heardTimer;        /* What it says ages. */
	QString m_lastState, m_lastHeard;   /* In the log. */
	int m_waiting = 0;          /* In the outbox. */
	bool m_reloadLater = false;  /* Pat has settings to read once the session is over. */
	bool m_reloadWhenQuiet = false;   /* The same, once Pat has answered everything. */
	bool m_applyLater = false;   /* The settings changed while it ran. */
	QTimer m_applyTimer;
	QDeadlineTimer m_idUntil {0};   /* The modem may still have its ID to send. */
};
