/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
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
	/** Ardop is this app's own. Mercury, Data2G and Vara are separate programs that
	 *  speak VARA's interface, and have the radio's audio; the app tunes and keys.
	 *  Packet is Dire Wolf, which also keys. Its radio is tuned by hand. */
	enum class Modem { Ardop, Mercury, Data2G, Vara, Packet };
	Modem modem = Modem::Ardop;         /**< In use now. Always one of @ref modems. */
	QList<Modem> modems {Modem::Ardop}; /**< To switch between. Never empty. */
	struct Address {
		QString host = QStringLiteral("127.0.0.1");
		int port = 8300;
	};
	bool runMercury = true;             /**< Start it, rather than find it at mercuryAt. */
	Address mercuryAt, data2gAt, varaAt;
	bool listen = true;                 /**< Record what the separate modem hears too, for the waterfall. */

	/* Packet has an FM radio of its own, so none of this is shared with the others. */
	enum class PacketPtt { Vox, Rts, Dtr, Cm108 };
	bool runDirewolf = true;            /**< Start it, rather than find it at packetAt. */
	QString direwolfPath;               /**< Empty to look in the usual places. */
	Address packetAt {QStringLiteral("127.0.0.1"), 8000};   /**< Dire Wolf's AGWPORT. */
	QString packetIn, packetOut;        /**< Sound devices, as Dire Wolf takes them. */
	QString packetInName, packetOutName;
	PacketPtt packetPtt = PacketPtt::Vox;
	QString packetSerial;               /**< For Rts and Dtr. */
	int packetBaud = 1200;
	int packetDelay = 300;              /**< From keying to the first data, in ms. */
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
	QString updateUrl = QStringLiteral("https://post73.fieldday.tools/api/v1/update");   /**< See updates.*. */
	QString ignoredVersion;     /**< Don't mention this one at startup. */
	bool showMap = true;        /**< In Find a gateway. */
	bool record = false;        /**< Have the modem record each session. */
	bool debugLog = false;      /**< Have the modem log every detail. */

	static Settings load();
	void save() const;
	bool complete() const { return validCallsign(callsign) && validLocator(locator); }

	static bool validCallsign(const QString &s);
	static bool validLocator(const QString &s);
	QString distance(double km) const;

	bool usesSerial() const { return radio == Radio::Icom || radio == Radio::Kenwood || radio == Radio::Yaesu; }
	bool packet() const { return modem == Modem::Packet; }
	bool startsMercury() const { return modem == Modem::Mercury && runMercury; }
	bool startsDirewolf() const { return packet() && runDirewolf; }
	bool packetSerialPtt() const { return packetPtt == PacketPtt::Rts || packetPtt == PacketPtt::Dtr; }
	/** What Dire Wolf reads when Post73 starts it. @p agwPort is where Pat finds it. */
	QString direwolfConfig(int agwPort) const;
	/** @p m takes audioIn and audioOut from here. Packet has its own. */
	bool usesSound(Modem m) const { return m == Modem::Ardop ? radio != Radio::Thetis : m == Modem::Mercury && runMercury; }
	/** @p m runs by itself, so audioIn is only for listening beside it. */
	bool listensBeside(Modem m) const { return listen && m != Modem::Ardop && m != Modem::Packet && !usesSound(m); }
	/** Where the modem in use is, unless this app starts it. */
	Address modemAddress() const;
	/** Makes sure that @ref modem is one of @ref modems, and that there is one. */
	void checkModems();
	/** What the modem is called in menus, "Packet" for one. modemName() is the program. */
	static QString modemTitle(Modem m);
	/** Post73 listens beside the separate modem. */
	bool listens() const { return listen && modem != Modem::Ardop; }
	/** What it listens to, as the modem program (ardopb) takes it. Empty if none is chosen. */
	QString listenDevice() const;
	/** Whether more than one program can record from @p device at a time. */
	static bool canShare(const QString &device);
	QString modemName() const;
	QString modemKey() const;          /**< "ardop", "mercury", "data2g", "vara" or "packet". */
	QString radioName() const;          /**< "Icom over USB" and so on. */
	QStringList radioArgs() const;      /**< The modem's options for it. */
};
