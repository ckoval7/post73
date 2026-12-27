#include "gateways.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QLocale>
#include <QUrl>
#include <QUrlQuery>
#include <cmath>

#include "settings.h"

namespace {
constexpr int kRecent = 10;
QString tr(const char *s) { return QCoreApplication::translate("Gateway", s); }
}

QString frequencyText(quint64 hz)
{
	return QStringLiteral("%1.%2.%3").arg(hz / 1000000)
		.arg(hz / 1000 % 1000, 3, 10, QChar('0')).arg(hz % 1000, 3, 10, QChar('0'));
}

QString whenText(const QDateTime &t, bool withTime)
{
	const QDate today = QDate::currentDate(), d = t.date();
	const QString clock = t.time().toString("HH:mm");
	if (!t.isValid())
		return {};
	if (d == today)
		return withTime ? tr("Today") + ' ' + clock : tr("today");
	if (d == today.addDays(-1))
		return withTime ? tr("Yesterday") + ' ' + clock : tr("yesterday");
	const QString day = QLocale().toString(d, d.year() == today.year() ? "MMM d" : "MMM d yyyy");
	return withTime ? day + ", " + clock : day;
}

QString Gateway::url() const
{
	QUrlQuery q;
	if (dialKhz > 0 && ardop())        /* Station::tune() does it for the others. */
		q.addQueryItem("freq", QString::number(dialKhz, 'f', 3));
	q.addQueryItem("bw", QString::number(bandwidth) + (ardop() ? "MAX" : ""));
	/* Pat knows Mercury only as a modem with VARA's interface. */
	return QStringLiteral("%1:///%2?%3").arg(ardop() ? "ardop" : "varahf", call, q.toString());
}

QString Gateway::frequency() const { return frequencyText(quint64(std::llround(dialKhz * 1000))); }

QString Gateway::label() const
{
	return dialKhz > 0 ? tr("%1 on %2, %3 Hz").arg(call, frequency()).arg(bandwidth)
			   : tr("%1, %2 Hz").arg(call).arg(bandwidth);
}

QString Gateway::band() const
{
	static const struct { double lo, hi; const char *name; } bands[] = {
		{1800, 2000, "160"}, {3500, 4000, "80"}, {5250, 5450, "60"}, {7000, 7300, "40"},
		{10100, 10150, "30"}, {14000, 14350, "20"}, {18068, 18168, "17"},
		{21000, 21450, "15"}, {24890, 24990, "12"}, {28000, 29700, "10"}, {50000, 54000, "6"}};
	for (const auto &b : bands)
		if (dialKhz >= b.lo && dialKhz <= b.hi)
			return b.name;
	return {};
}

QString Gateway::direction() const
{
	static const char *names[] = {
		QT_TRANSLATE_NOOP("Gateway", "North"), QT_TRANSLATE_NOOP("Gateway", "Northeast"),
		QT_TRANSLATE_NOOP("Gateway", "East"), QT_TRANSLATE_NOOP("Gateway", "Southeast"),
		QT_TRANSLATE_NOOP("Gateway", "South"), QT_TRANSLATE_NOOP("Gateway", "Southwest"),
		QT_TRANSLATE_NOOP("Gateway", "West"), QT_TRANSLATE_NOOP("Gateway", "Northwest")};
	return km < 0 ? QString() : tr(names[((int(std::lround(bearing / 45.0)) % 8) + 8) % 8]);
}

QJsonObject Gateway::toJson() const
{
	return {{"call", call}, {"modem", modem}, {"khz", dialKhz}, {"bw", bandwidth}, {"km", km}, {"bearing", bearing}};
}

Gateway Gateway::fromJson(const QJsonObject &o)
{
	Gateway g;
	g.call = o["call"].toString();
	g.modem = o["modem"].toString(g.modem);
	g.dialKhz = o["khz"].toDouble();
	g.bandwidth = o["bw"].toInt(500);
	g.km = o["km"].toDouble(-1);
	g.bearing = o["bearing"].toDouble();
	return g;
}

Gateway Gateway::fromPat(const QJsonObject &o, const QString &modem)
{
	Gateway g;
	g.modem = modem;
	g.call = o["callsign"].toString();
	g.km = o["distance"].toDouble(-1);
	g.bearing = o["azimuth"].toDouble();
	const QUrlQuery q(QUrl(o["url"].toString()));
	g.dialKhz = q.queryItemValue("freq").toDouble();
	QString bw = q.queryItemValue("bw");
	g.bandwidth = bw.remove("MAX").remove("FORCED").toInt();
	if (g.bandwidth <= 0)
		g.bandwidth = g.ardop() ? 500 : 2300;
	return g;
}

GatewayLog::GatewayLog()
{
	const QJsonObject o = Files::read(Files::path("gateways.json")).object();
	for (const QJsonValue &v : o["recent"].toArray())
		m_recent << Gateway::fromJson(v.toObject());
	m_tries = o["tries"].toObject();
	m_lastConnected = QDateTime::fromString(o["last_connected"].toString(), Qt::ISODate).toLocalTime();
}

void GatewayLog::save() const
{
	QJsonArray r;
	for (const Gateway &g : m_recent)
		r << g.toJson();
	Files::write(Files::path("gateways.json"), QJsonDocument(QJsonObject {
		{"recent", r}, {"tries", m_tries},
		{"last_connected", m_lastConnected.toUTC().toString(Qt::ISODate)}}));
}

QList<Gateway> GatewayLog::recent(const QString &modem) const
{
	QList<Gateway> l;
	for (const Gateway &g : m_recent)
		if (g.modem == modem)
			l << g;
	return l;
}

void GatewayLog::use(const Gateway &g)
{
	for (int i = m_recent.size() - 1; i >= 0; i--)
		if (m_recent[i].key() == g.key())
			m_recent.removeAt(i);
	m_recent.prepend(g);
	while (m_recent.size() > kRecent)
		m_recent.removeLast();
	save();
}

void GatewayLog::record(const Gateway &g, bool answered)
{
	const QDateTime now = QDateTime::currentDateTime();
	m_tries[g.key()] = QJsonObject {{"at", now.toUTC().toString(Qt::ISODate)}, {"ok", answered}};
	if (answered)
		m_lastConnected = now;
	save();
}

QString GatewayLog::lastTry(const Gateway &g) const
{
	const QJsonObject t = m_tries[g.key()].toObject();
	if (t.isEmpty())
		return tr("Not tried");
	const QString when = whenText(
		QDateTime::fromString(t["at"].toString(), Qt::ISODate).toLocalTime(), false);
	return (t["ok"].toBool() ? tr("Connected %1") : tr("No answer %1")).arg(when);
}
