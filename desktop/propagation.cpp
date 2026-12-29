/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "propagation.h"

#include <QCoreApplication>
#include <algorithm>
#include <cmath>

namespace {
constexpr double kEarth = 6371, kPi = 3.14159265358979323846;
double rad(double d) { return d * kPi / 180; }
double deg(double r) { return r * 180 / kPi; }
double logistic(double x) { return 1 / (1 + std::exp(-x)); }

/* Cosine of the sun's angle from overhead. */
double sun(double lat, double lon, const QDateTime &utc)
{
	const double day = utc.date().dayOfYear();
	const double decl = rad(-23.44) * std::cos(2 * kPi * (day + 10) / 365);
	const double hour = utc.time().msecsSinceStartOfDay() / 3.6e6;
	const double angle = rad(15 * (hour - 12) + lon);
	return std::sin(rad(lat)) * std::sin(decl) + std::cos(rad(lat)) * std::cos(decl) * std::cos(angle);
}

/* The highest frequency returned straight down, in MHz. The F layer builds up
 * with the sun and takes hours to fade after sunset, so it is weakest just
 * before dawn. */
double criticalFrequency(double lat, double lon, const QDateTime &utc)
{
	double drive = 0;
	for (int h = 0; h <= 12; h++) {
		const double s = sun(lat, lon, utc.addSecs(-3600 * h));
		drive = std::max(drive, std::sqrt(std::max(0.0, s)) * std::exp(-h / 4.0));
	}
	return 3.2 + 6.3 * drive;
}

/* 1 / cos of the angle at which a hop of this length meets a layer. */
double obliquity(double hopKm, double height)
{
	const double half = hopKm / (2 * kEarth), ratio = kEarth / (kEarth + height);
	const double up = std::atan2(std::cos(half) - ratio, std::sin(half));
	const double s = ratio * std::cos(std::max(0.0, up));
	return 1 / std::sqrt(1 - s * s);
}
}

Propagation::Place Propagation::fromLocator(const QString &grid)
{
	const QByteArray g = grid.trimmed().toUpper().toLatin1();
	Place p;
	if (g.size() < 4 || g[0] < 'A' || g[0] > 'R' || g[1] < 'A' || g[1] > 'R' || !isdigit(g[2])
	    || !isdigit(g[3]))
		return p;
	p.lon = (g[0] - 'A') * 20 - 180 + (g[2] - '0') * 2 + 1;
	p.lat = (g[1] - 'A') * 10 - 90 + (g[3] - '0') + 0.5;
	if (g.size() >= 6 && g[4] >= 'A' && g[4] <= 'X' && g[5] >= 'A' && g[5] <= 'X') {
		p.lon += -1 + (g[4] - 'A' + 0.5) / 12;
		p.lat += -0.5 + (g[5] - 'A' + 0.5) / 24;
	}
	p.valid = true;
	return p;
}

double Propagation::chance(const Place &from, double bearing, double km, double khz, const QDateTime &when)
{
	if (!from.valid || km < 0 || khz <= 0)
		return 0.5;
	const QDateTime utc = when.toUTC();
	const double f = khz / 1000;

	/* The middle of the path. */
	const double lat1 = rad(from.lat), d = km / 2 / kEarth, b = rad(bearing);
	const double lat = std::asin(std::sin(lat1) * std::cos(d) + std::cos(lat1) * std::sin(d) * std::cos(b));
	const double lon = from.lon + deg(std::atan2(std::sin(b) * std::sin(d) * std::cos(lat1),
						     std::cos(d) - std::sin(lat1) * std::sin(lat)));

	/* Does it come back down? */
	const int hops = std::max(1, int(std::ceil(km / 3000)));
	const double hop = std::max(1.0, km / hops);
	const double muf = criticalFrequency(deg(lat), lon, utc) * obliquity(hop, 300);
	const double bent = logistic((muf / f - 1.0) / 0.08);

	/* Is it strong enough? Loss over the distance and in the D layer, against
	 * the noise of a residential area, in 500 Hz. */
	const double slant = std::max(600.0, km * 1.05);
	double loss = 32.4 + 20 * std::log10(f) + 20 * std::log10(slant) + 3 * (hops - 1) + 9;
	const double angle = std::acos(std::clamp(sun(deg(lat), lon, utc), -1.0, 1.0));
	const double day = std::max(0.0, std::cos(0.881 * std::min(angle, rad(102))));
	loss += hops * 677 * obliquity(hop, 100) * 1.3 * std::pow(day, 1.3) / (std::pow(f + 1.4, 1.98) + 10.2);
	const double noise = 72.5 - 27.7 * std::log10(f) - 204 + 27;
	const double strong = logistic((20 - loss - noise - 10) / 6);

	/* A nearby station is heard along the ground whatever the sky does. */
	const double ground = 0.8 * logistic((50 - km) / 12);
	return std::max(bent * strong, ground);
}

QString Propagation::words(double chance)
{
	if (chance >= 0.6)
		return QCoreApplication::translate("Propagation", "Good");
	if (chance >= 0.25)
		return QCoreApplication::translate("Propagation", "Fair");
	return QCoreApplication::translate("Propagation", "Poor");
}
