/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>

/** Where the app keeps its files, and small helpers for reading them. */
namespace Files {
void setDataDir(const QString &dir);   /**< Call once, before anything else. */
enum class Adopt { Ready, Busy, Failed };
/** Gives the folder of the app's earlier name its new one, with all that is in it.
 *  Ready: it is done, or there was nothing to do. Busy: the app of that name is
 *  running. Failed: the old folder is as it was. */
Adopt adopt(const QString &older, const QString &dir);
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
	/** Ardop is this app's own. The others are separate programs that speak
	 *  VARA's interface, and have the radio's audio; the app tunes and keys. */
	enum class Modem { Ardop, Mercury, Vara };
	Modem modem = Modem::Ardop;
	bool runMercury = true;             /**< Start it, rather than find it at modemHost. */
	QString modemHost = QStringLiteral("127.0.0.1");
	int modemPort = 8300;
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
	bool tryNext = true;        /**< Call the next gateway when one does not answer. */
	bool anyBand = false;       /**< Then also on tryBands, not only the first one's band. */
	QStringList tryBands {"80", "40", "30", "20"};
	int tryCalls = 3;           /**< Calls to each gateway. */
	double tryKm = 1609;        /**< No farther than this; 0 for any distance. */
	QString cms = QStringLiteral("cms.winlink.org:8772");   /**< For mail over the internet. */
	bool showMap = true;        /**< In Find a gateway. */
	bool record = false;        /**< Have the modem record each session. */

	static Settings load();
	void save() const;
	bool complete() const { return validCallsign(callsign) && validLocator(locator); }

	static bool validCallsign(const QString &s);
	static bool validLocator(const QString &s);
	QString distance(double km) const;

	bool usesSerial() const { return radio == Radio::Icom || radio == Radio::Kenwood || radio == Radio::Yaesu; }
	bool startsMercury() const { return modem == Modem::Mercury && runMercury; }
	/** A sound card is chosen here, for whichever modem this app starts. */
	bool usesSound() const { return modem == Modem::Ardop ? radio != Radio::Thetis : startsMercury(); }
	QString modemName() const;
	QString modemKey() const;          /**< "ardop", "mercury" or "vara". */
	QString radioName() const;          /**< "Icom over USB" and so on. */
	QStringList radioArgs() const;      /**< The modem's options for it. */
};
