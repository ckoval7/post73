#pragma once
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>

/** Where the app keeps its files, and small helpers for reading them. */
namespace Files {
void setDataDir(const QString &dir);   /**< Call once, before anything else. */
QString path(const QString &name);
bool isolated();                       /**< --data-dir was given. */
void setIsolated(bool on);
QJsonDocument read(const QString &file);
bool write(const QString &file, const QJsonDocument &doc);
}

/** What the person has chosen. Saved as settings.json. */
struct Settings {
	QString callsign;
	QString locator;
	enum class Radio { Thetis, Icom, Kenwood, Yaesu, Flrig };
	Radio radio = Radio::Thetis;
	QString audioIn, audioOut;          /**< Sound device ids, unless Thetis. */
	QString audioInName, audioOutName;  /**< To show while one is unplugged. */
	QString serialPort;                 /**< Icom, Kenwood and Yaesu. */
	int baud = 115200;
	QString flrigHost = QStringLiteral("127.0.0.1");
	int flrigPort = 12345;
	QString tciHost = QStringLiteral("127.0.0.1");
	int tciPort = 50001;
	int drive = 100;            /**< Transmit audio level, percent. */
	bool miles = true;
	bool headersFirst = false;  /**< Ask which messages to download. */
	bool record = false;        /**< Have the modem record each session. */

	static Settings load();
	void save() const;
	bool complete() const { return validCallsign(callsign) && validLocator(locator); }

	static bool validCallsign(const QString &s);
	static bool validLocator(const QString &s);
	QString distance(double km) const;

	bool usesSerial() const { return radio == Radio::Icom || radio == Radio::Kenwood || radio == Radio::Yaesu; }
	QString radioName() const;          /**< "Icom over USB" and so on. */
	QStringList radioArgs() const;      /**< The modem's options for it. */
};
