/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "settings.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QLocale>
#include <QLockFile>
#include <QObject>
#include <QRegularExpression>
#include <QSaveFile>

namespace {
QString g_dir;
bool g_isolated = false;
const QStringList kRadioKeys {"thetis", "icom", "kenwood", "yaesu", "flrig"};   /* As Settings::Radio. */
const QStringList kModemKeys {"ardop", "mercury", "vara"};   /* As Settings::Modem. */
}

void Files::setDataDir(const QString &dir)
{
	g_dir = QDir(dir).absolutePath();
	QDir().mkpath(g_dir);
}

Files::Adopt Files::adopt(const QString &older, const QString &dir)
{
	if (!QFile::exists(older + "/settings.json") || QFile::exists(dir + "/settings.json"))
		return Adopt::Ready;
	{
		QLockFile lock(older + "/running.lock");
		lock.setStaleLockTime(0);
		if (!lock.tryLock(100))
			return Adopt::Busy;
	}	/* Let go of it, because Windows does not rename a folder with an open file. */
	/* A folder that is there without settings is only in the way if it is
	 * not empty, and then rename() fails. */
	QDir().rmdir(dir);
	return QDir().rename(older, dir) ? Adopt::Ready : Adopt::Failed;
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
	s.modemHost = o["modem_host"].toString(s.modemHost);
	s.modemPort = o["modem_port"].toInt(s.modemPort);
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
	s.showMap = o["show_map"].toBool(s.showMap);
	s.cms = o["cms"].toString(s.cms);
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
	Files::write(Files::path("settings.json"), QJsonDocument(QJsonObject {
		{"callsign", callsign},
		{"locator", locator},
		{"radio", kRadioKeys[int(radio)]},
		{"modem", modemKey()},
		{"run_mercury", runMercury},
		{"modem_host", modemHost},
		{"modem_port", modemPort},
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
		{"show_map", showMap},
		{"cms", cms},
		{"try_next", tryNext},
		{"any_band", anyBand},
		{"try_bands", QJsonArray::fromStringList(tryBands)},
		{"try_calls", tryCalls},
		{"try_km", tryKm},
	}));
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

QString Settings::modemName() const
{
	switch (modem) {
	case Modem::Ardop: return QStringLiteral("ARDOP");
	case Modem::Mercury: return QStringLiteral("Mercury");
	case Modem::Vara: return QStringLiteral("VARA HF");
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

QStringList Settings::radioArgs() const
{
	if (radio == Radio::Thetis)
		return {"--tci", QStringLiteral("%1:%2").arg(tciHost).arg(tciPort)};
	const QString ptt =
		radio == Radio::Flrig
			? QStringLiteral("flrig:%1:%2").arg(flrigHost).arg(flrigPort)
			: QStringLiteral("%1:%2:%3")
				  .arg(radio == Radio::Icom ? "civ" : kRadioKeys[int(radio)], serialPort)
				  .arg(baud);
	if (modem != Modem::Ardop)
		return {"--ptt", ptt};
	return {"--audio", audioIn, audioOut, "--ptt", ptt};
}

QString Settings::distance(double km) const
{
	return miles ? QStringLiteral("%1 mi").arg(qRound(km * 0.621371))
		     : QStringLiteral("%1 km").arg(qRound(km));
}
