/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "positions.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

#include "mailfolders.h"

namespace {
constexpr double kPerDegree = 60 * 10000;

bool parseGrid(const QString &t, double *lat, double *lon)
{
	static const QRegularExpression grid("^[A-R]{2}[0-9]{2}([A-X]{2}([0-9]{2})?)?$",
					     QRegularExpression::CaseInsensitiveOption);
	if (!grid.match(t).hasMatch())
		return false;
	const QByteArray g = t.toUpper().toLatin1();
	double x = (g[0] - 'A') * 20 + (g[2] - '0') * 2, y = (g[1] - 'A') * 10 + (g[3] - '0');
	double wide = 2;                       /* The square's width. It is half as high. */
	if (g.size() > 4) {
		wide /= 24;
		x += (g[4] - 'A') * wide;
		y += (g[5] - 'A') * wide / 2;
	}
	if (g.size() > 6) {
		wide /= 10;
		x += (g[6] - '0') * wide;
		y += (g[7] - '0') * wide / 2;
	}
	/* The middle of the square. */
	*lon = x + wide / 2 - 180;
	*lat = y + wide / 4 - 90;
	return true;
}

/* The messages in a directory that are position reports. */
QList<PositionReport> reports(const QString &dir)
{
	QList<PositionReport> out;
	for (const QFileInfo &i : QDir(dir).entryInfoList({"*.b2f"}, QDir::Files)) {
		QFile f(i.filePath());
		PositionReport r;
		/* A report is a few hundred bytes. */
		if (i.size() > 16 * 1024 || !f.open(QIODevice::ReadOnly)
		    || !PositionReport::parse(f.readAll(), &r))
			continue;
		r.mid = i.completeBaseName();
		out << r;
	}
	return out;
}
}

bool parseCoordinate(const QString &text, bool latitude, double *value)
{
	static const QRegularExpression form(
		"^([NSEW])?\\s*([+-])?\\s*(\\d{1,3}(?:\\.\\d+)?)"
		"(?:[\\s-]+(\\d{1,2}(?:\\.\\d+)?)(?:[\\s-]+(\\d{1,2}(?:\\.\\d+)?))?)?\\s*([NSEW])?$"),
		marks(QString::fromUtf8("[\u00b0\u00ba'\"\u2032\u2033\u2019\u201d:]"));
	const auto m = form.match(text.toUpper().replace(marks, " ").trimmed());
	if (!m.hasMatch())
		return false;
	const QString before = m.captured(1), after = m.captured(6), letter = before + after, sign = m.captured(2);
	if (letter.size() > 1 || (!letter.isEmpty() && !sign.isEmpty())
	    || (!letter.isEmpty() && !QString(latitude ? "NS" : "EW").contains(letter)))
		return false;
	double v = 0, unit = 1;
	for (int i = 3; i <= 5 && !m.captured(i).isEmpty(); i++, unit /= 60) {
		const double part = m.captured(i).toDouble();
		/* Only the last number may have a fraction. */
		if ((i > 3 && part >= 60) || (i < 5 && !m.captured(i + 1).isEmpty() && m.captured(i).contains('.')))
			return false;
		v += part * unit;
	}
	if (v > (latitude ? 90 : 180))
		return false;
	*value = sign == "-" || letter == "S" || letter == "W" ? -v : v;
	return true;
}

bool parsePlace(const QString &text, double *lat, double *lon)
{
	static const QRegularExpression spaced("^([+-]?\\d+(?:\\.\\d+)?)\\s+([+-]?\\d+(?:\\.\\d+)?)$");
	const QString t = text.trimmed();
	if (parseGrid(t, lat, lon))
		return true;
	QStringList parts = t.split(',');
	if (const auto m = spaced.match(t); m.hasMatch())
		parts = {m.captured(1), m.captured(2)};
	return parts.size() == 2 && parseCoordinate(parts[0], true, lat) && parseCoordinate(parts[1], false, lon);
}

double reportable(double degrees)
{
	return std::round(degrees * kPerDegree) / kPerDegree;
}

QString coordinateText(double value, bool latitude)
{
	const qint64 n = std::llround(std::abs(value) * kPerDegree), whole = qint64(kPerDegree);
	const char *letters = latitude ? "NS" : "EW";
	const char letter = letters[value < 0 ? 1 : 0];
	return QStringLiteral("%1%2 %3' %4").arg(n / whole).arg(QChar(0xb0))
		.arg(double(n % whole) / 10000, 0, 'f', 4).arg(QLatin1Char(letter));
}

bool PositionReport::parse(const QByteArray &file, PositionReport *r)
{
	const MailMessage m = MailFolders::parseHeader(file);
	if (m.mid.isEmpty() || !m.to.contains("QTH", Qt::CaseInsensitive))
		return false;
	const qsizetype crlf = file.indexOf("\r\n\r\n"), lf = file.indexOf("\n\n");
	if (crlf < 0 && lf < 0)
		return false;
	const QString body = QString::fromLatin1(file.mid(crlf >= 0 ? crlf + 4 : lf + 2));
	bool date = false, lat = false, lon = false;
	r->comment.clear();
	for (const QString &line : body.split('\n')) {
		const qsizetype colon = line.indexOf(':');
		const QString key = line.left(colon).trimmed().toUpper(), value = line.mid(colon + 1).trimmed();
		if (colon < 1)
			continue;
		if (key == "DATE") {
			r->when = QDateTime::fromString(value, "yyyy/MM/dd HH:mm");
			r->when.setTimeSpec(Qt::UTC);
			date = r->when.isValid();
		} else if (key == "LATITUDE") {
			lat = parseCoordinate(value, true, &r->lat);
		} else if (key == "LONGITUDE") {
			lon = parseCoordinate(value, false, &r->lon);
		} else if (key == "COMMENT") {
			r->comment = value;
		}
	}
	return date && lat && lon;
}

QList<PositionReport> PositionReport::find(const QString &outbox, const QStringList &sent)
{
	QList<PositionReport> all = reports(outbox);
	for (PositionReport &r : all)
		r.state = Waiting;
	for (const QString &dir : sent)
		all += reports(dir);

	QHash<QDateTime, State> deleted;
	for (const PositionReport &r : std::as_const(all))
		if (r.deletes() && deleted.value(r.when) != DeleteWaiting)
			deleted[r.when] = r.state == Waiting ? DeleteWaiting : DeleteSent;
	QList<PositionReport> out;
	for (PositionReport r : std::as_const(all)) {
		if (r.deletes())
			continue;
		if (r.state == Sent)
			r.state = deleted.value(r.when, Sent);
		out << r;
	}
	std::stable_sort(out.begin(), out.end(),
			 [](const PositionReport &a, const PositionReport &b) { return a.when > b.when; });
	return out;
}
