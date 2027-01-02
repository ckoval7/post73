/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QTcpSocket>
#include <QTimer>
#include <functional>

#include "settings.h"

/**
 * Runs the programs the app is built on, the modem (ardopb) and the Winlink
 * client (Pat), so that the person never has to see or configure either.
 *
 * Each run picks free ports, so an ardopb, rigctld or Pat that is already
 * running is not in the way. Pat's settings are written here each time.
 *
 * The modem is started with --parent, which makes it unkey the radio and exit
 * when this program goes away for any reason, including a crash. It is never
 * killed while that has a chance to work.
 *
 * With Mercury, Data2G or VARA in place of ARDOP, ardopb only tunes and keys the radio.
 * Mercury is started here too unless the person runs it themselves.
 *
 * For packet there is no ardopb. Dire Wolf has the sound and keys the radio, and the
 * person tunes it.
 */
class Station : public QObject {
	Q_OBJECT
public:
	static constexpr int kIdMs = 12000;    /* Mercury's ID starts at about 5 s and takes 4. */

	explicit Station(QObject *parent = nullptr);
	~Station() override;

	/** Read callsign and so on from a Pat this person already uses. */
	bool importFromPat(Settings *s) const;

	/** The full path of a program that ships with the app. */
	static QString program(const QString &name);
	/** An installed Mercury, the one with a window if there is one, or empty. */
	static QString mercury();
	/** Dire Wolf: the one chosen in @p s, or one found on this computer, or empty. */
	static QString direwolf(const Settings &s);

	/** Post73 started Mercury, and it has its own window. */
	bool mercuryWindow() const { return m_settings.startsMercury() && m_external.program().contains("mercury-ui"); }

	void start(const Settings &s);       /**< Also restarts with new settings. */
	void stop();                         /**< Blocks until both have stopped. */

	/** Tunes the radio, trying again for a few seconds if it is busy. Waits for a closing ID. */
	void tune(quint64 hz);

	/** The person says they have tuned the radio here. For packet only. */
	void tunedByHand(quint64 hz) { emit frequency(hz); }

	/** Writes Pat's settings. Pat reads them when it starts, so restartPat() follows. */
	bool writePatConfig(const Settings &s);
	/** Whether Pat answers other stations. Takes effect with writePatConfig(). */
	void setAnswering(bool on) { m_answering = on; }
	bool answering() const { return m_answering; }
	/**
	 * Ends Pat and starts it again. Pat can reload its settings by itself, but then it
	 * may keep a connection to the modem, which takes only one: no call gets through
	 * until Pat ends.
	 */
	void restartPat();
	void setPassword(const QString &password);
	bool hasPassword() const;

	/** The radio answers, or is tuned by hand, though the separate modem may be missing. */
	bool radioUp() const { return m_radioUp && m_settings.modem != Settings::Modem::Ardop; }
	quint16 patPort() const { return m_patPort; }
	quint16 telemetryPort() const
	{
		return m_basePort && (m_settings.modem == Settings::Modem::Ardop || m_settings.listens()) ? quint16(m_basePort + 2) : 0;
	}
	/**
	 * Tunes the radio for Mercury, Data2G or VARA, once it is safe to. Pat could, but
	 * it tunes back as soon as a session ends, and these modems send the
	 * callsign some seconds after that: it would go out on the wrong frequency.
	 */
	void tune(quint64 hz, std::function<void(bool)> done);
	/** A session with somebody is over, so an ID may still follow. */
	void sessionEnded() { if (m_settings.modem != Settings::Modem::Ardop && !m_settings.packet()) m_idUntil.setRemainingTime(kIdMs); }
	/** Look again whether the separate modem is there, after a call that could not start. */
	void recheckModem();
	QString mailboxDir() const { return m_mailbox; }
	QString problem() const { return m_problem; }

	/** Ends a packet session at once. Without Post73's own Dire Wolf, this does nothing. */
	void restartDirewolf();
	/**
	 * Dire Wolf before 1.8 remembers what it last sent to a station. The next session
	 * with that station then stands still for a minute while Pat waits for it to go out.
	 * So Post73 starts it afresh between sessions.
	 */
	bool staleDirewolf() const { return m_oldDirewolf && m_settings.startsDirewolf(); }

	/** Adds a line on what the app does to the log. */
	void note(const QString &line) { log(QStringLiteral("App"), line); }
	/** The same for any program. Passwords are taken out. */
	void log(const QString &source, const QString &line);

signals:
	void started();
	void frequency(quint64 hz);          /**< 0 when unknown. */
	void modemUp();
	void modemDown(const QString &why);
	void patFailed(const QString &why);
	/** Post73 can't hear what the separate modem hears. The modem itself may be fine. */
	void notListening(const QString &why);
	/** The modem is ending a session because hardly any data got through. */
	void poorLink();
	/** How loud the last packet was, by Dire Wolf's scale, where about 50 is right. */
	void packetLevel(int level);
	/** What the modem, Pat or the app did, as it happens. */
	void logged(const QString &source, const QString &line);

private:
	/* Parts of the constructor. */
	void connectModem();
	void connectPat();
	void connectExternal();
	void connectLook();
	void connectRig();
	void connectListener();
	void readPat();
	void readExternal();
	void readRig();
	void tryTune();
	void startModem();
	void startPat();
	void stopModem();
	void stopExternal();
	void readModem();
	void pollRig();
	void startMercury();
	void startDirewolf();
	void readDirewolf(const QString &line);
	/* Another ardopb, which only records from the separate modem's sound device. It
	 * starts after that modem and stops before it, so as not to be in its way. */
	void startListener();
	void stopListener();
	void readListener();
	void startExternal();        /**< Whichever of the two the settings ask for. */
	bool startsExternal() const { return m_settings.startsMercury() || m_settings.startsDirewolf(); }
	QString externalHost() const;
	void lookForModem();
	void checkUp();
	void rigIsUp();
	void checkSilence();
	quint16 modemPort() const;
	bool pickPorts();
	void keepSecret(const QString &password);

	Settings m_settings;
	QProcess m_modem, m_pat, m_external;   /* The last is Mercury or Dire Wolf. */
	QProcess m_listener;
	QTimer m_listenRetry;
	QTimer m_modemRetry, m_patRetry, m_rigTimer, m_externalRetry, m_lookTimer;
	QTcpSocket m_look;
	QTcpSocket m_rig;
	QByteArray m_rigBuf;
	QDeadlineTimer m_idUntil {0}, m_tuneUntil {0};
	std::function<void(bool)> m_tuned;
	quint64 m_tuneHz = 0;
	QTimer m_tuneTimer;
	QFile m_log, m_mercuryLog;
	QString m_mailbox, m_problem, m_listenProblem;
	QByteArray m_patLine;        /* Not finished yet. */
	QStringList m_secrets;       /* Passwords, never to be logged. */
	quint16 m_basePort = 0, m_patPort = 0;
	bool m_patAgain = false;     /* Pat was ended to start it again. */
	bool m_answering = false;    /* Never saved: each start of the app begins without. */
	bool m_wanted = false, m_up = false;
	QElapsedTimer m_modemSince;  /* Since it was started. */
	bool m_oldDirewolf = false;
	bool m_modemHeard = false;   /* It has printed something. */
	bool m_radioUp = false, m_externalUp = false;   /* m_up is both. */
	int m_patFailures = 0;
	quint64 m_tuneTo = 0;
	int m_tuneTries = 0;
};
