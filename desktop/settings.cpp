#include "settings.h"

#include <QDir>
#include <QFile>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>

namespace {
QString g_dir;
bool g_isolated = false;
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
	s.tciHost = o["tci_host"].toString(s.tciHost);
	s.tciPort = o["tci_port"].toInt(s.tciPort);
	s.drive = qBound(1, o["drive"].toInt(s.drive), 100);
	s.miles = o["miles"].toBool(s.miles);
	s.headersFirst = o["headers_first"].toBool();
	s.record = o["record"].toBool();
	return s;
}

void Settings::save() const
{
	Files::write(Files::path("settings.json"), QJsonDocument(QJsonObject {
		{"callsign", callsign},
		{"locator", locator},
		{"tci_host", tciHost},
		{"tci_port", tciPort},
		{"drive", drive},
		{"miles", miles},
		{"headers_first", headersFirst},
		{"record", record},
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

QString Settings::distance(double km) const
{
	return miles ? QStringLiteral("%1 mi").arg(qRound(km * 0.621371))
		     : QStringLiteral("%1 km").arg(qRound(km));
}
