/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QJsonArray>
#include <QMainWindow>
#include <QMenu>
#include <QPointer>
#include <QTimer>
#include <QTableView>
#include <QTextBrowser>
#include <QToolButton>
#include <functional>
#include <memory>

#include "gateways.h"
#include "heard.h"
#include "livelog.h"
#include "signalreport.h"
#include "mailmodel.h"
#include "patclient.h"
#include "radiopanel.h"
#include "settings.h"
#include "station.h"
#include "telemetryclient.h"

class ComposeWindow;
class GatewayDialog;
class MapWindow;
class SettingsDialog;
class QMessageBox;
class QSplitter;
class QVBoxLayout;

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
	/* The person's own folders come after these, and all count as Own. */
	enum Folder { Inbox, Outbox, Sent, Drafts, Archive, Deleted, Own };

	void buildMenus();
	void buildCentre();
	void about();
	void connectStation();
	void connectTimers();
	void connectTelemetry();
	void connectPat();

	/* Mail. */
	Folder folder() const;
	static QString box(Folder f);
	QString box() const;                    /* What Pat calls the folder shown. */
	QString boxDir(const QString &box) const;
	void loadFolders();
	void folderMenu(const QPoint &at);
	QString newFolder();
	void renameFolder();
	void removeFolder();
	void emptyDeleted();
	void refresh();
	void loadFolder();
	void showList(const QList<MailMessage> &list);
	void selectionChanged();
	void showMessage(const MailMessage &m);
	void clearReader();
	bool selected(MailMessage *m) const;    /* Only if it is just one. */
	QList<MailMessage> selection() const;
	void updateActions();
	void updateCounts();
	void compose(const MailMessage &m);
	void reply(bool all);
	void replyToForm(const MailMessage &m, const QString &file);
	void forward();
	void editAsNew();
	void composeWith(const MailMessage &m);
	void removeSelected();
	/** One after another, then shows what is left. */
	void forEach(const QList<MailMessage> &l, const QString &problem,
		     const std::function<void(const MailMessage &, PatClient::Reply)> &what);
	void moveSelected(const QString &to);
	void fillMoveMenu();
	void markUnread();
	void saveMessage();
	void printMessage();
	void addSender();
	void newForm();
	void waitForForm(const QUrl &url, const QString &key, const MailMessage &answered);
	void viewForm(const QString &file);
	void request();
	void sendPosition();
	void deletePosition();
	void messageLog();
	void queued();
	void saveAttachment(const QString &name);
	void openAddressBook();
	void failed(const QString &what, const QByteArray &why);
	QList<MailMessage> drafts() const;
	void storeDrafts(const QList<MailMessage> &l);

	/* Radio. */
	void editSettings(bool guided);
	void useSettings(const SettingsDialog &d);
	void applySettings();
	void reloadPat(const std::function<void(bool)> &then);
	void findGateway();
	void enterGateway();
	void connectNow();
	void dial(const PatClient::Reply &done);
	void connectInternet();
	void stopSession();
	void sessionOver(bool ok, const QByteArray &why);
	void showOnMap(bool noAnswer);
	void explainFailure(bool answered, bool noAnswer, bool triedAll, const QByteArray &why);
	void openWithOutbox(QMessageBox *b, const QString &reason);
	void afterSession();
	void onStatus(bool connected, const QString &remote, bool listening);
	void setAnswering(bool on);
	void onCall(const QString &from);
	void callOver();
	void onPrompt(const QJsonObject &p);
	std::function<QString()> addChoices(QVBoxLayout *l, const QJsonArray &options);
	void onFrequency(quint64 hz);
	void onPatReady(bool ready);
	void onProgress(const QJsonObject &p);
	void onPatLog(const QString &l);
	void onLink(const LinkStatus &s);
	void setModem(bool up, const QString &why);
	void onFrame(const FrameRecord &f);
	void updateSession();
	void enableActions();
	/** What the status bar and the panel say of the session. */
	struct Words {
		QString session, note;
		RadioPanel::Activity card;
	};
	Words idleWords() const;
	Words callingWords() const;
	Words connectedWords() const;
	Words endingWords() const;
	QString addHeard(QString *note);
	RadioPanel::Activity activity(const QString &detail) const;
	void updateSignals();
	void showLog();
	void showMap();
	void updateMap(const QString &session);
	/** The strip under the toolbar. Empty hides it. */
	void showResult(const QString &text, bool done);
	QString mailMoved() const;
	void beginSession();
	bool canConnect() const;

	Settings m_settings;
	Station *m_station;
	PatClient *m_pat;
	TelemetryClient *m_telemetry;
	GatewayLog m_log;

	QListWidget *m_folders;
	MailModel *m_model;
	QSortFilterProxyModel *m_filter;
	QTableView *m_table;
	QLineEdit *m_search;
	QWidget *m_reader;
	QLabel *m_subject, *m_meta, *m_empty;
	QTextBrowser *m_text;
	QWidget *m_files;
	RadioPanel *m_panel;
	QSplitter *m_split;         /* Mail above, the radio panel below. */
	QWidget *m_strip;
	QLabel *m_stripText;
	QToolButton *m_stripClose;
	QLabel *m_dot, *m_stRadio, *m_stChannel, *m_stSession, *m_stLast;
	QAction *m_reply, *m_replyAll, *m_forward, *m_delete, *m_archive, *m_unread, *m_asNew, *m_saveAct,
		*m_printAct = nullptr, *m_addSender, *m_connectAct,
		*m_stopAct, *m_findAct, *m_enterAct, *m_settingsAct, *m_guideAct, *m_internetAct, *m_answerAct;

	QMenu *m_messageMenu, *m_moveMenu;

	QString m_keep;             /* Message to stay on across a refresh. */
	MailMessage m_open;         /* The one in the reading pane, with its text. */
	quint64 m_hz = 0;
	bool m_modemUp = false;
	bool m_patUp = false;
	Heard m_heard;              /* Others on this frequency. */
	SignalReport m_signal;
	QTimer m_heardTimer;        /* What it says ages. */
	QString m_modemWhy;         /* Why not. */
	QPointer<GatewayDialog> m_finder;
	LiveLog m_live;
	std::unique_ptr<MapWindow> m_map;
	QString m_lastState, m_lastHeard;   /* In the log. */
	int m_waiting = 0;

	/* The session in progress. */
	RadioPanel::Session m_session = RadioPanel::Session::None;
	Gateway m_gateway;
	bool m_internet = false;     /* To Winlink itself, without the radio. */
	bool m_reloadLater = false;  /* Pat has settings to read once this is over. */
	bool m_applyLater = false;   /* The settings changed while it ran. */
	bool m_answered = false, m_stopped = false;
	QString m_progress, m_lastLog, m_promptId;
	qint64 m_eventsAt = 0;       /* Pat's record of sessions, when this one began. */
	QString m_sentTitle, m_receivedTitle;   /* The last ones. */
	QString m_farEnd;           /* Why the far end gave up, in its words. */
	QPointer<QDialog> m_prompt;
	quint64 m_run = 0;

	/* Answering other stations. */
	bool m_listening = false;    /* Pat says it is. */
	bool m_incoming = false;     /* The session in progress is one that called here. */
	int m_received = 0;
	QString m_calledAt;
	QString m_lastCall;          /* How the last one went. */

	/* Trying one gateway after another. */
	void prepareToTry();
	void call();
	bool tryNext(bool noAnswer);
	void tuneAndCall();
	void endTrying();
	bool m_trying = false, m_busySkip = false;
	QList<Gateway> m_queue;
	struct Tried { Gateway gateway; bool busy; };
	QList<Tried> m_tried;        /* Before the one being called now. */
	int m_called = 0, m_total = 0, m_busy = 0, m_closed = 0;
	quint64 m_homeHz = 0;        /* Where the dial was before. */
	QTimer m_settle;             /* Listens on a new frequency before calling. */
	QTimer m_busyWait;
};
