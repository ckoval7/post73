/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "settings.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QLocale>
#include <QObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <algorithm>
#include <utility>

namespace {
QString g_dir;
bool g_isolated = false;
const QStringList kRadioKeys {"thetis", "icom", "kenwood", "yaesu", "flrig"};   /* As Settings::Radio. */
const QStringList kModemKeys {"ardop", "mercury", "data2g", "vara", "packet"};   /* As Settings::Modem. */
const QStringList kPttKeys {"vox", "rts", "dtr", "cm108"};   /* As Settings::PacketPtt. */

/* Dire Wolf splits lines at spaces, and wants a quote doubled inside quotes. */
QString quoted(QString s)
{
	s.remove('\r').remove('\n');
	return '"' + s.replace('"', "\"\"") + '"';
}

void read(const QJsonObject &o, const QString &key, Settings::Address *a)
{
	a->host = o[key + "_host"].toString(a->host);
	a->port = o[key + "_port"].toInt(a->port);
}

void write(QJsonObject *o, const QString &key, const Settings::Address &a)
{
	(*o)[key + "_host"] = a.host;
	(*o)[key + "_port"] = a.port;
}
}

void Files::setDataDir(const QString &dir)
{
	g_dir = QDir(dir).absolutePath();
	QDir().mkpath(g_dir);
}

QString Files::path(const QString &name) { return g_dir + QLatin1Char('/') + name; }
bool Files::isolated() { return g_isolated; }
void Files::setIsolated(bool on) { g_isolated = on; }

QJsonDocument Files::read(const QString &file)
{
	QFile f(file);
	if (!f.open(QIODevice::ReadOnly))
		return {};
	return QJsonDocument::fromJson(f.readAll());
}

bool Files::write(const QString &file, const QJsonDocument &doc)
{
	/* QSaveFile replaces the file only once it is wholly written, so a
	 * crash or a full disk cannot leave half a drafts folder. */
	QSaveFile f(file);
	if (!f.open(QIODevice::WriteOnly))
		return false;
	f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
	f.write(doc.toJson());
	return f.commit();
}

Settings Settings::load()
{
	Settings s;
	s.miles = QLocale::system().measurementSystem() != QLocale::MetricSystem;
	const QJsonObject o = Files::read(Files::path("settings.json")).object();
	s.callsign = o["callsign"].toString();
	s.locator = o["locator"].toString();
	const int radio = int(kRadioKeys.indexOf(o["radio"].toString()));
	s.radio = radio < 0 ? Radio::Thetis : Radio(radio);
	s.modem = Modem(qMax(0, int(kModemKeys.indexOf(o["modem"].toString()))));
	s.runMercury = o["run_mercury"].toBool(s.runMercury);
	/* Up to 0.6.0 there was one address for these three, and only one modem to use. */
	for (auto [key, at] : {std::pair("mercury", &s.mercuryAt), std::pair("data2g", &s.data2gAt), std::pair("vara", &s.varaAt)}) {
		if (s.modemKey() == key)
			read(o, "modem", at);
		read(o, key, at);
	}
	if (o.contains("modems"))
		s.modems.clear();
	else
		s.modems << s.modem;
	for (const QJsonValue &key : o["modems"].toArray())
		if (const qsizetype i = kModemKeys.indexOf(key.toString()); i >= 0)
			s.modems << Modem(i);
	s.checkModems();
	s.listen = o["listen"].toBool(s.listen);
	s.runDirewolf = o["run_direwolf"].toBool(s.runDirewolf);
	s.direwolfPath = o["direwolf_path"].toString();
	read(o, "packet", &s.packetAt);
	s.packetIn = o["packet_in"].toString();
	s.packetOut = o["packet_out"].toString();
	s.packetInName = o["packet_in_name"].toString();
	s.packetOutName = o["packet_out_name"].toString();
	s.packetPtt = PacketPtt(qMax(0, int(kPttKeys.indexOf(o["packet_ptt"].toString()))));
	s.packetSerial = o["packet_serial"].toString();
	s.packetBaud = o["packet_baud"].toInt() == 9600 ? 9600 : 1200;
	s.packetDelay = qBound(50, o["packet_delay"].toInt(s.packetDelay), 2000);
	s.audioIn = o["audio_in"].toString();
	s.audioOut = o["audio_out"].toString();
	s.audioInName = o["audio_in_name"].toString();
	s.audioOutName = o["audio_out_name"].toString();
	s.serialPort = o["serial_port"].toString();
	s.baud = o["baud"].toInt(s.baud);
	s.flrigHost = o["flrig_host"].toString(s.flrigHost);
	s.flrigPort = o["flrig_port"].toInt(s.flrigPort);
	s.tciHost = o["tci_host"].toString(s.tciHost);
	s.tciPort = o["tci_port"].toInt(s.tciPort);
	s.drive = qBound(1, o["drive"].toInt(s.drive), 100);
	s.miles = o["miles"].toBool(s.miles);
	s.headersFirst = o["headers_first"].toBool();
	s.record = o["record"].toBool();
	s.debugLog = o["debug_log"].toBool();
	s.showMap = o["show_map"].toBool(s.showMap);
	s.cms = o["cms"].toString(s.cms);
	s.updateUrl = o["update_url"].toString(s.updateUrl);
	s.ignoredVersion = o["ignored_version"].toString();
	s.tryNext = o["try_next"].toBool(s.tryNext);
	s.anyBand = o["any_band"].toBool();
	if (o.contains("try_bands"))
		s.tryBands = o["try_bands"].toVariant().toStringList();
	s.tryCalls = qBound(1, o["try_calls"].toInt(s.tryCalls), 15);
	s.tryKm = o["try_km"].toDouble(s.tryKm);
	return s;
}

void Settings::save() const
{
	QJsonObject o {
		{"callsign", callsign},
		{"locator", locator},
		{"radio", kRadioKeys[int(radio)]},
		{"modem", modemKey()},
		{"run_mercury", runMercury},
		{"listen", listen},
		{"run_direwolf", runDirewolf},
		{"direwolf_path", direwolfPath},
		{"packet_in", packetIn},
		{"packet_out", packetOut},
		{"packet_in_name", packetInName},
		{"packet_out_name", packetOutName},
		{"packet_ptt", kPttKeys[int(packetPtt)]},
		{"packet_serial", packetSerial},
		{"packet_baud", packetBaud},
		{"packet_delay", packetDelay},
		{"audio_in", audioIn},
		{"audio_out", audioOut},
		{"audio_in_name", audioInName},
		{"audio_out_name", audioOutName},
		{"serial_port", serialPort},
		{"baud", baud},
		{"flrig_host", flrigHost},
		{"flrig_port", flrigPort},
		{"tci_host", tciHost},
		{"tci_port", tciPort},
		{"drive", drive},
		{"miles", miles},
		{"headers_first", headersFirst},
		{"record", record},
		{"debug_log", debugLog},
		{"show_map", showMap},
		{"cms", cms},
		{"ignored_version", ignoredVersion},
		{"try_next", tryNext},
		{"any_band", anyBand},
		{"try_bands", QJsonArray::fromStringList(tryBands)},
		{"try_calls", tryCalls},
		{"try_km", tryKm},
	};
	QJsonArray on;
	for (Modem m : modems)
		on << kModemKeys[int(m)];
	o["modems"] = on;
	write(&o, "mercury", mercuryAt);
	write(&o, "data2g", data2gAt);
	write(&o, "vara", varaAt);
	write(&o, "packet", packetAt);
	/* Left out as a rule, so that a later version can use another address. */
	if (updateUrl != Settings().updateUrl)
		o["update_url"] = updateUrl;
	Files::write(Files::path("settings.json"), QJsonDocument(o));
}

bool Settings::validCallsign(const QString &s)
{
	static const QRegularExpression re("^[A-Z0-9]{3,7}(-([1-9]|1[0-5]|[A-Z]))?$");
	return re.match(s).hasMatch();
}

bool Settings::validLocator(const QString &s)
{
	static const QRegularExpression re("^[A-R]{2}[0-9]{2}([a-x]{2})?$",
					   QRegularExpression::CaseInsensitiveOption);
	return re.match(s).hasMatch();
}

QString Settings::modemKey() const { return kModemKeys[int(modem)]; }

void Settings::checkModems()
{
	std::sort(modems.begin(), modems.end());
	modems.erase(std::unique(modems.begin(), modems.end()), modems.end());
	if (modems.isEmpty())
		modems << Modem::Ardop;
	if (!modems.contains(modem))
		modem = modems.first();
}

Settings::Address Settings::modemAddress() const
{
	switch (modem) {
	case Modem::Ardop: break;
	case Modem::Mercury: return mercuryAt;
	case Modem::Data2G: return data2gAt;
	case Modem::Vara: return varaAt;
	case Modem::Packet: return packetAt;
	}
	return {};
}

QString Settings::modemTitle(Modem m)
{
	if (m == Modem::Packet)
		return QObject::tr("Packet");
	Settings s;
	s.modem = m;
	return s.modemName();
}

QString Settings::modemName() const
{
	switch (modem) {
	case Modem::Ardop: return QStringLiteral("ARDOP");
	case Modem::Mercury: return QStringLiteral("Mercury");
	case Modem::Data2G: return QStringLiteral("Data2G");
	case Modem::Vara: return QStringLiteral("VARA HF");
	case Modem::Packet: return QStringLiteral("Dire Wolf");
	}
	return {};
}

QString Settings::radioName() const
{
	switch (radio) {
	case Radio::Thetis: return QObject::tr("Thetis over TCI");
	case Radio::Icom: return QObject::tr("Icom over USB");
	case Radio::Kenwood: return QObject::tr("Kenwood over CAT");
	case Radio::Yaesu: return QObject::tr("Yaesu over CAT");
	case Radio::Flrig: return QObject::tr("Radio through flrig");
	}
	return {};
}

QString Settings::listenDevice() const
{
#ifdef Q_OS_WIN
	/* The id is only the start of the name, which is all that Dire Wolf sees. */
	return packet() ? packetInName : audioIn;
#else
	return packet() ? packetIn : audioIn;
#endif
}

/* On Linux, a name with a colon is a card itself, such as plughw:CARD=CODEC,DEV=0.
 * Only one program can record from that. The others go through the sound server. */
bool Settings::canShare(const QString &device)
{
#ifdef Q_OS_WIN
	Q_UNUSED(device);
	return true;
#else
	return !device.contains(':');
#endif
}

QString Settings::direwolfConfig(int agwPort) const
{
	QStringList l {
		"# Post73 writes this file each time it starts Dire Wolf, so changes made here are lost.",
		"ADEVICE " + quoted(packetIn) + ' ' + quoted(packetOut),
		"ARATE 48000",
		"ACHANNELS 1",
		"CHANNEL 0",
		"MYCALL " + callsign,
		QStringLiteral("MODEM %1").arg(packetBaud),
		QStringLiteral("TXDELAY %1").arg(packetDelay / 10)};   /* It counts in 10 ms. */
	if (packetPtt == PacketPtt::Cm108)
		l << "PTT CM108";
	else if (packetSerialPtt())
		l << "PTT " + quoted(packetSerial) + (packetPtt == PacketPtt::Rts ? " RTS" : " DTR");
	/* Only Pat connects, so nothing else is offered or announced on the network. */
	l << QStringLiteral("AGWPORT %1").arg(agwPort) << "KISSPORT 0" << "DNSSD 0";
	return l.join('\n') + '\n';
}

QStringList Settings::radioArgs() const
{
	if (radio == Radio::Thetis)
		return {"--tci", QStringLiteral("%1:%2").arg(tciHost).arg(tciPort)};
	QString ptt;
	if (radio == Radio::Flrig) {
		ptt = QStringLiteral("flrig:%1:%2").arg(flrigHost).arg(flrigPort);
	} else {
		const QString protocol = radio == Radio::Icom ? "civ" : kRadioKeys[int(radio)];
		ptt = QStringLiteral("%1:%2:%3").arg(protocol, serialPort).arg(baud);
	}
	if (modem != Modem::Ardop)
		return {"--ptt", ptt};
	return {"--audio", audioIn, audioOut, "--ptt", ptt};
}

QString Settings::distance(double km) const
{
	return miles ? QStringLiteral("%1 mi").arg(qRound(km * 0.621371))
		     : QStringLiteral("%1 km").arg(qRound(km));
}
