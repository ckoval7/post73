/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "gateways.h"
#include "propagation.h"

#include <QCoreApplication>
#include <QDir>
#include <QHash>
#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <cmath>
#include <tuple>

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

QString Gateway::url(int calls) const
{
	if (packet())                      /* Tuned by hand, and Dire Wolf decides the rest. */
		return QStringLiteral("ax25:///") + call;
	QUrlQuery q;
	if (dialKhz > 0 && ardop())        /* Station::tune() does it for the others. */
		q.addQueryItem("freq", QString::number(dialKhz, 'f', 3));
	q.addQueryItem("bw", QString::number(bandwidth) + (ardop() ? "MAX" : ""));
	if (calls > 0 && ardop())          /* The others decide that themselves. */
		q.addQueryItem("connect_requests", QString::number(calls));
	/* Pat knows Mercury and Data2G only as modems with VARA's interface. */
	return QStringLiteral("%1:///%2?%3").arg(ardop() ? "ardop" : "varahf", call, q.toString());
}

QString Gateway::frequency() const { return frequencyText(quint64(std::llround(dialKhz * 1000))); }

QString Gateway::label() const
{
	return dialKhz > 0 ? tr("%1 on %2, %3").arg(call, frequency(), width())
			   : tr("%1, %2").arg(call, width());
}

QString Gateway::width() const { return (packet() ? tr("%1 baud") : tr("%1 Hz")).arg(bandwidth); }

QString Gateway::bandName(const QString &band)
{
	return band == QLatin1String("70cm") ? tr("70 cm") : tr("%1 meters").arg(band);
}

QStringList Gateway::bands(const QString &modem)
{
	if (modem == QLatin1String("packet"))
		return {"10", "6", "2", "1.25", "70cm"};
	return {"160", "80", "60", "40", "30", "20", "17", "15", "10"};
}

QString Gateway::band() const
{
	static const struct { double lo, hi; const char *name; } bands[] = {
		{1800, 2000, "160"}, {3500, 4000, "80"}, {5250, 5450, "60"}, {7000, 7300, "40"},
		{10100, 10150, "30"}, {14000, 14350, "20"}, {18068, 18168, "17"},
		{21000, 21450, "15"}, {24890, 24990, "12"}, {28000, 29700, "10"}, {50000, 54000, "6"},
		{144000, 148000, "2"}, {219000, 225000, "1.25"}, {420000, 450000, "70cm"}};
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
	return {{"call", call}, {"modem", modem}, {"khz", dialKhz}, {"bw", bandwidth}, {"km", km}, {"bearing", bearing},
		{"hours", double(hours)}};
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
	g.hours = quint32(o["hours"].toDouble(kAlways));
	return g;
}

QString Gateway::hoursText() const
{
	if ((hours & kAlways) == kAlways)
		return tr("All day");
	int start = -1, end = -1;
	for (int h = 0; h < 24; h++) {
		const bool on = hours >> h & 1, before = hours >> ((h + 23) % 24) & 1;
		if (on == before)
			continue;
		int &edge = on ? start : end;
		if (edge >= 0)
			return tr("Several times");
		edge = h;
	}
	if (start < 0)
		return tr("Never");
	const auto local = [](int utcHour) {
		return QDateTime(QDate::currentDate(), QTime(utcHour, 0), Qt::UTC).toLocalTime().toString("HH:mm");
	};
	return tr("%1 to %2").arg(local(start), local(end));
}

namespace {
/* "18-06" is from 18:00 to 06:59 UTC. Winlink does not write down that it is
 * UTC, but the hours only make sense that way: 80 meters is given as 00-13 in
 * the central US and as 17-08 in Switzerland, night time in both. */
quint32 parseHours(const QString &text)
{
	static const QRegularExpression range("(\\d{1,2})\\s*-\\s*(\\d{1,2})");
	quint32 bits = 0;
	for (auto it = range.globalMatch(text); it.hasNext();) {
		const auto m = it.next();
		const int from = m.captured(1).toInt() % 24, to = m.captured(2).toInt() % 24;
		for (int h = from;; h = (h + 1) % 24) {
			bits |= 1u << h;
			if (h == to)
				break;
		}
	}
	return bits ? bits : Gateway::kAlways;
}

QString hoursKey(const QString &call, double hz, const QString &modes)
{
	return QStringLiteral("%1 %2 %3").arg(call).arg(hz, 0, 'f', 0).arg(modes);
}

/* Pat's interface does not pass the hours on, but they are in the list it
 * keeps on disk, as Winlink sent it. The file is named after the kinds of
 * gateway asked for, so take the newest. */
QHash<QString, quint32> hoursFromPatFile(const QString &modem)
{
	QHash<QString, quint32> all;
	const bool mercury = modem == QLatin1String("mercury");
	const QDir dir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/pat");
	const QFileInfoList files = dir.entryInfoList({mercury ? "rmslist*MERCURY*.json" : "rmslist*.json"}, QDir::Files, QDir::Time);
	if (files.isEmpty())
		return all;
	const QJsonObject list = Files::read(files.first().filePath()).object();
	for (const QJsonValue &g : list["Gateways"].toArray())
		for (const QJsonValue &c : g["GatewayChannels"].toArray()) {
			if (mercury && c["ServiceCode"].toString() != QLatin1String("MERCURY"))
				continue;
			all[hoursKey(g["Callsign"].toString(), c["Frequency"].toDouble(),
				     mercury ? modem : c["SupportedModes"].toString())]
				|= parseHours(c["OperatingHours"].toString());
		}
	return all;
}
}

QList<Gateway> Gateway::listFromPat(const QByteArray &json, const Settings &s)
{
	const QString modem = s.modemKey();
	/* "Packet 1200". "Robust Packet" is another modem's. */
	static const QRegularExpression packetSpeed("^Packet\\s+(\\d+)", QRegularExpression::CaseInsensitiveOption);
	const QHash<QString, quint32> hours = hoursFromPatFile(modem);
	QList<Gateway> all;
	QSet<QString> seen;
	for (const QJsonValue &v : QJsonDocument::fromJson(json).array()) {
		Gateway g;
		g.modem = modem;
		g.call = v["callsign"].toString();
		g.grid = v["gridsquare"].toString();
		g.km = v["distance"].toDouble(-1);
		g.bearing = v["azimuth"].toDouble();
		const int speed = packetSpeed.match(v["modes"].toString()).captured(1).toInt();
		if (s.packet() && speed != s.packetBaud)
			continue;
		const QUrlQuery q(QUrl(v["url"].toString()));
		g.dialKhz = q.queryItemValue("freq").toDouble();
		QString bw = q.queryItemValue("bw");
		g.bandwidth = bw.remove("MAX").remove("FORCED").toInt();
		if (s.packet())
			g.bandwidth = speed;
		else if (g.bandwidth <= 0)
			g.bandwidth = g.ardop() ? 500 : 2300;
		g.hours = hours.value(hoursKey(g.call, v["freq"]["hz"].toDouble(), modem == QLatin1String("mercury") ? modem : v["modes"].toString()), kAlways);
		/* One with two sets of hours is listed twice, now with both. */
		const QString id = QStringLiteral("%1/%2").arg(g.key()).arg(g.bandwidth);
		if (!seen.contains(id))
			all << g;
		seen << id;
	}
	return all;
}

double chanceOf(const Gateway &g, const Settings &s, const QDateTime &now)
{
	return Propagation::chance(Propagation::fromLocator(s.locator), g.bearing, g.km, g.dialKhz, now);
}

QList<Gateway> gatewaysToTry(const QList<Gateway> &all, const Gateway &first, const Settings &s,
			     const GatewayLog &log, const QDateTime &now, int *closed)
{
	struct Entry {
		Gateway g;
		QString band;
		bool favorite;
		double score;
	};
	const auto better = [](const Entry &a, const Entry &b) { return a.score > b.score; };
	QList<Entry> list;
	*closed = 0;
	for (const Gateway &g : all) {
		const QString band = g.band();
		if (g.key() == first.key() || band.isEmpty())
			continue;
		if (first.packet() && std::abs(g.dialKhz - first.dialKhz) > 0.5)
			continue;
		if (band != first.band() && !(s.anyBand && s.tryBands.contains(band)))
			continue;
		if (s.tryKm > 0 && (g.km < 0 || g.km > s.tryKm))
			continue;
		if (!g.openAt(now)) {
			++*closed;
			continue;
		}
		list << Entry {g, band, log.isFavorite(g), chanceOf(g, s, now) * log.weight(g)};
	}
	std::stable_sort(list.begin(), list.end(), [](const Entry &a, const Entry &b) { return a.g.km < b.g.km; });
	std::stable_sort(list.begin(), list.end(), better);

	/* One that did not answer on its best frequency is less likely to on the next. */
	QHash<QString, int> before;
	before[first.call + first.band()] = 1;
	for (Entry &e : list)
		e.score *= std::pow(0.5, before[e.g.call + e.band]++);
	std::stable_sort(list.begin(), list.end(), better);

	/* A band is as good as its three best. Changing bands takes time and may
	 * need a tuner, so each is finished before the next. */
	QHash<QString, QPair<int, double>> best;
	for (const Entry &e : list)
		if (auto &b = best[e.band]; b.first < 3) {
			b.first++;
			b.second += e.score;
		}
	const auto rank = [&](const Entry &e) {
		return std::make_tuple(!e.favorite, e.band != first.band(), -best[e.band].second, e.band);
	};
	std::stable_sort(list.begin(), list.end(), [&](const Entry &a, const Entry &b) { return rank(a) < rank(b); });
	QList<Gateway> out;
	for (const Entry &e : list)
		out << e.g;
	return out;
}

GatewayLog::GatewayLog()
{
	const QJsonObject o = Files::read(Files::path("gateways.json")).object();
	for (const QJsonValue &v : o["recent"].toArray())
		m_recent << Gateway::fromJson(v.toObject());
	for (const QJsonValue &v : o["favorites"].toArray())
		m_favorites << Gateway::fromJson(v.toObject());
	m_tries = o["tries"].toObject();
	m_lastConnected = QDateTime::fromString(o["last_connected"].toString(), Qt::ISODate).toLocalTime();
}

void GatewayLog::save() const
{
	QJsonArray r, f;
	for (const Gateway &g : m_recent)
		r << g.toJson();
	for (const Gateway &g : m_favorites)
		f << g.toJson();
	Files::write(Files::path("gateways.json"), QJsonDocument(QJsonObject {
		{"recent", r}, {"favorites", f}, {"tries", m_tries},
		{"last_connected", m_lastConnected.toUTC().toString(Qt::ISODate)}}));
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
	const QString at = now.toUTC().toString(Qt::ISODate);
	QJsonObject t = m_tries[g.key()].toObject();
	t["at"] = at;
	t["ok"] = answered;
	t["silent"] = answered ? 0 : t["silent"].toInt() + 1;     /* Calls since it last answered. */
	if (answered) {
		t["answers"] = t["answers"].toInt() + 1;
		t["answered"] = at;
	}
	m_tries[g.key()] = t;
	if (answered)
		m_lastConnected = now;
	save();
}

void GatewayLog::connectedNow()
{
	m_lastConnected = QDateTime::currentDateTime();
	save();
}

double GatewayLog::weight(const Gateway &g) const
{
	const QJsonObject t = m_tries[g.key()].toObject();
	double w = 1;
	if (t["answers"].toInt() > 0) {
		w = 3;
	} else {
		/* It is there, though not heard on this frequency yet. */
		for (auto it = m_tries.begin(); it != m_tries.end(); ++it)
			if (it.key().startsWith(g.call + '@') && it.value().toObject()["answers"].toInt() > 0)
				w = 2;
	}
	return w * std::pow(0.8, std::min(t["silent"].toInt(), 5));
}

bool GatewayLog::isFavorite(const Gateway &g) const
{
	return std::any_of(m_favorites.begin(), m_favorites.end(),
			   [&](const Gateway &f) { return f.call == g.call && f.modem == g.modem; });
}

void GatewayLog::setFavorite(const Gateway &g, bool on)
{
	m_favorites.erase(std::remove_if(m_favorites.begin(), m_favorites.end(),
					 [&](const Gateway &f) { return f.call == g.call && f.modem == g.modem; }),
			  m_favorites.end());
	if (on)
		m_favorites << g;
	save();
}

QList<Gateway> GatewayLog::choices(const QString &modem) const
{
	QList<Gateway> all;
	for (const Gateway &g : m_recent)
		if (g.modem == modem)
			all << g;
	for (const Gateway &f : m_favorites)
		if (f.modem == modem && std::none_of(all.begin(), all.end(), [&](const Gateway &g) { return g.call == f.call; }))
			all << f;
	return all;
}

QString GatewayLog::history(const Gateway &g) const
{
	const QJsonObject t = m_tries[g.key()].toObject();
	const int n = t["answers"].toInt();
	if (n == 0)
		return {};
	const QString when = whenText(QDateTime::fromString(t["answered"].toString(), Qt::ISODate).toLocalTime());
	return n == 1 ? tr("Answered once: %1").arg(when) : tr("Answered %1 times, last: %2").arg(n).arg(when);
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
