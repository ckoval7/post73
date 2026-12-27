#pragma once
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QTcpSocket>
#include <QTimer>

#include "settings.h"

/**
 * Runs the two programs the app is built on, the modem (ardopb) and the Winlink
 * client (Pat), so that the person never has to see or configure either.
 *
 * Each run picks free ports, so an ardopb, rigctld or Pat that is already
 * running is not in the way. Pat's settings are written here each time.
 *
 * The modem is started with --parent, which makes it unkey the radio and exit
 * when this program goes away for any reason, including a crash. It is never
 * killed while that has a chance to work.
 */
class Station : public QObject {
	Q_OBJECT
public:
	explicit Station(QObject *parent = nullptr);
	~Station() override;

	/** Read callsign and so on from a Pat this person already uses. */
	bool importFromPat(Settings *s) const;

	/** The full path of a program that ships with the app. */
	static QString program(const QString &name);

	void start(const Settings &s);       /**< Also restarts with new settings. */
	void stop();                         /**< Blocks until both have stopped. */

	/** Tunes the radio, trying again for a few seconds if it is busy. */
	void tune(quint64 hz);

	/** Writes Pat's settings; the caller then asks Pat to reload. */
	bool writePatConfig(const Settings &s);
	void setPassword(const QString &password);
	bool hasPassword() const;

	quint16 patPort() const { return m_patPort; }
	quint16 telemetryPort() const { return m_basePort ? quint16(m_basePort + 2) : 0; }
	QString mailboxDir() const { return m_mailbox; }
	QString problem() const { return m_problem; }

signals:
	void started();
	void frequency(quint64 hz);          /**< 0 when unknown. */
	void modemUp();
	void modemDown(const QString &why);
	void patFailed(const QString &why);

private:
	void startModem();
	void startPat();
	void stopModem();
	void readModem();
	void pollRig();
	bool pickPorts();

	Settings m_settings;
	QProcess m_modem, m_pat;
	QTimer m_modemRetry, m_patRetry, m_rigTimer;
	QTcpSocket m_rig;
	QByteArray m_rigBuf;
	QFile m_log;
	QString m_mailbox, m_problem;
	quint16 m_basePort = 0, m_patPort = 0;
	bool m_wanted = false, m_up = false;
	int m_patFailures = 0;
	quint64 m_tuneTo = 0;
	int m_tuneTries = 0;
};
