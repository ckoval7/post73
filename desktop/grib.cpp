/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "grib.h"

#include <QTimeZone>
#include <algorithm>

namespace Grib {
namespace {
constexpr qsizetype kMostPoints = 300000;      /* In one grid. */
constexpr qsizetype kMostValues = 20000000;    /* In one file. */

/* A section of a message. Reading past its end gives zeros and clears ok. */
class Bytes {
public:
	Bytes() = default;
	Bytes(const uchar *p, qsizetype n) : m_p(p), m_n(n) {}
	qsizetype size() const { return m_n; }
	/* Octets are numbered from 1, as in the WMO's tables. */
	quint32 u(qsizetype octet, int bytes = 1)
	{
		if (octet < 1 || octet - 1 + bytes > m_n) {
			ok = false;
			return 0;
		}
		quint32 v = 0;
		for (int i = 0; i < bytes; i++)
			v = v << 8 | m_p[octet - 1 + i];
		return v;
	}
	/* The first bit is the sign. */
	int s(qsizetype octet, int bytes)
	{
		const quint32 v = u(octet, bytes), sign = 1u << (8 * bytes - 1);
		return v & sign ? -int(v & (sign - 1)) : int(v);
	}
	/* The next section, which starts with its length, @p from bytes on. */
	Bytes section(qsizetype from)
	{
		if (from < 0 || from + 3 > m_n) {
			ok = false;
			return {};
		}
		const qsizetype length = u(from + 1, 3);
		if (length < 4 || length > m_n - from) {
			ok = false;
			return {};
		}
		return {m_p + from, length};
	}
	bool bit(qsizetype n) const { return n / 8 < m_n && (m_p[n / 8] >> (7 - n % 8) & 1); }
	bool ok = true;

private:
	const uchar *m_p = nullptr;
	qsizetype m_n = 0;
};

bool fieldOf(quint32 table, quint32 parameter, quint32 level, Field *f)
{
	if (table < 1 || table > 3)              /* Only these are the same everywhere. */
		return false;
	const bool ground = level == 1 || level == 105;
	switch (parameter) {
	case 2: *f = Pressure; return level == 102;
	case 11: *f = Temperature; return ground;
	case 33: *f = WindEast; return ground;
	case 34: *f = WindNorth; return ground;
	case 59: *f = Rain; return true;
	case 71: *f = Clouds; return true;
	case 100: *f = Waves; return true;
	default: return false;
	}
}

/* To the units in Reading. */
double converted(Field f, double v)
{
	switch (f) {
	case Pressure: return v / 100;
	case Temperature: return v - 273.15;
	case Rain: return v * 3600;
	default: return v;
	}
}

/* When the model ran, and the time this is for. */
bool readTimes(Bytes &product, QDateTime *run, QDateTime *when)
{
	const int year = int(product.u(25) - 1) * 100 + int(product.u(13));
	*run = QDateTime(QDate(year, int(product.u(14)), int(product.u(15))),
			 QTime(int(product.u(16)), int(product.u(17))), QTimeZone::utc());
	static const QMap<quint32, qint64> units {{0, 60}, {1, 3600}, {2, 86400}, {10, 3 * 3600}, {11, 6 * 3600}, {12, 12 * 3600}};
	const quint32 unit = product.u(18), kind = product.u(21);
	/* A total or an average over some time counts for when that ends. */
	quint32 steps = 0;
	if (kind == 10)
		steps = product.u(19, 2);
	else
		steps = product.u(kind >= 2 && kind <= 5 ? 20 : 19);
	if (!product.ok || !run->isValid() || !units.contains(unit))
		return false;
	*when = run->addSecs(steps * units[unit]);
	return when->isValid();
}

struct Layout {
	Grid grid;                 /* Without values. */
	bool fromEast = false, fromSouth = false, columns = false;

	/* Where the value n in the file goes. */
	qsizetype place(qsizetype n) const
	{
		qsizetype x = columns ? n / grid.ny : n % grid.nx;
		qsizetype y = columns ? n % grid.ny : n / grid.nx;
		if (fromEast)
			x = grid.nx - 1 - x;
		if (!fromSouth)
			y = grid.ny - 1 - y;
		return y * grid.nx + x;
	}
};

bool readLayout(Bytes &g, Layout *l)
{
	if (g.u(6) != 0)                         /* Not latitude and longitude. */
		return false;
	l->grid.nx = int(g.u(7, 2));
	l->grid.ny = int(g.u(9, 2));
	const double lat1 = g.s(11, 3) / 1000.0, lon1 = g.s(14, 3) / 1000.0;
	const double lat2 = g.s(18, 3) / 1000.0, lon2 = g.s(21, 3) / 1000.0;
	const quint32 scan = g.u(28);
	l->fromEast = scan & 128;
	l->fromSouth = scan & 64;
	l->columns = scan & 32;
	if (!g.ok || l->grid.nx < 2 || l->grid.ny < 2 || qsizetype(l->grid.nx) * l->grid.ny > kMostPoints)
		return false;
	l->grid.south = l->fromSouth ? lat1 : lat2;
	const double north = l->fromSouth ? lat2 : lat1;
	l->grid.west = l->fromEast ? lon2 : lon1;
	double wide = (l->fromEast ? lon1 : lon2) - l->grid.west;
	if (wide <= 0)                           /* Across 180 degrees. */
		wide += 360;
	if (l->grid.south < -90 || north > 90 || north <= l->grid.south || std::abs(l->grid.west) > 360
	    || wide <= 0 || wide > 360)
		return false;
	l->grid.dy = (north - l->grid.south) / (l->grid.ny - 1);
	l->grid.dx = wide / (l->grid.nx - 1);
	return true;
}

/* @p missing is empty, or a section with a bit for each point. */
bool readValues(Bytes &d, Bytes &missing, const Layout &l, Field f, double decimal, QList<float> *out)
{
	const quint32 flags = d.u(4) >> 4;
	const int binary = d.s(5, 2);
	const quint32 reference = d.u(7, 4);
	const int bits = int(d.u(11));
	if (!d.ok || flags != 0 || bits > 32)    /* Only simple packing of real numbers. */
		return false;
	const double least = (reference >> 31 ? -1 : 1) * std::ldexp(double(reference & 0xffffff), 4 * (int(reference >> 24 & 127) - 64) - 24);
	const qsizetype count = qsizetype(l.grid.nx) * l.grid.ny;
	const qsizetype have = (d.size() - 11) * 8;
	/* A ready-made map of missing points, by number, isn't supported. */
	if (missing.size() && (missing.u(5, 2) != 0 || (missing.size() - 6) * 8 < count))
		return false;

	out->fill(NAN, count);
	qsizetype at = 0;                        /* In bits. */
	for (qsizetype n = 0; n < count; n++) {
		if (missing.size() && !missing.bit(6 * 8 + n))
			continue;
		if (at + bits > have)
			return false;
		quint32 packed = 0;
		for (int b = 0; b < bits; b++)
			packed = packed << 1 | quint32(d.bit(11 * 8 + at + b));
		at += bits;
		const double v = converted(f, (least + std::ldexp(double(packed), binary)) * decimal);
		(*out)[l.place(n)] = std::isfinite(v) && std::abs(v) < 1e6 ? float(v) : float(NAN);
	}
	return true;
}

/* One message, without the 8 bytes it starts with. One that isn't understood is left out. */
void readMessage(Bytes body, Forecast *out, qsizetype *total)
{
	Bytes product = body.section(0);
	qsizetype at = product.size();
	const quint32 flags = product.u(8);
	Field field;
	QDateTime run, when;
	if (!body.ok || !(flags & 128) || !fieldOf(product.u(4), product.u(9), product.u(10), &field)
	    || !readTimes(product, &run, &when))
		return;
	Bytes grid = body.section(at);
	at += grid.size();
	Bytes missing;
	if (flags & 64) {
		missing = body.section(at);
		at += missing.size();
	}
	Bytes data = body.section(at);
	Layout l;
	if (!body.ok || !readLayout(grid, &l))
		return;
	*total += qsizetype(l.grid.nx) * l.grid.ny;
	if (*total > kMostValues
	    || !readValues(data, missing, l, field, std::pow(10, -product.s(27, 2)), &l.grid.values))
		return;
	if (!out->run.isValid() || run > out->run)
		out->run = run;
	out->noaa = product.u(5) == 7;
	out->times[when][field] = l.grid;
}

/* Through b and c, bent toward a and d. */
double curve(double a, double b, double c, double d, double t)
{
	return b + t / 2 * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
}
}

double Grid::sample(double lat, double lon) const
{
	double east = std::fmod(lon - west, 360);
	if (east < 0)
		east += 360;
	if (east > 360 - 1e-6)                   /* Just west of the edge, from rounding. */
		east = 0;
	const double x = std::min(east / dx, nx - 1.0), y = (lat - south) / dy;
	if (values.isEmpty() || east / dx > nx - 1 + 1e-6 || !(y >= -1e-6 && y <= ny - 1 + 1e-6))
		return NAN;
	const int x0 = std::clamp(int(x), 0, nx - 2), y0 = std::clamp(int(y), 0, ny - 2);
	const double fx = x - x0, fy = std::clamp(y - y0, 0.0, 1.0);
	/* Next to land, waves have values on one side only. */
	if (std::isnan(at(x0 + (fx > 0.5 ? 1 : 0), y0 + (fy > 0.5 ? 1 : 0))))
		return NAN;
	double sum = 0, weights = 0;
	for (int i = 0; i < 4; i++) {
		const double v = at(x0 + i % 2, y0 + i / 2);
		const double w = (i % 2 ? fx : 1 - fx) * (i / 2 ? fy : 1 - fy);
		if (std::isnan(v))
			continue;
		sum += w * v;
		weights += w;
	}
	return sum / weights;
}

Grid Grid::finer(int n) const
{
	Grid g = *this;
	g.nx = (nx - 1) * n + 1;
	g.ny = (ny - 1) * n + 1;
	g.dx = dx / n;
	g.dy = dy / n;
	g.values.resize(qsizetype(g.nx) * g.ny);
	const auto value = [this](int x, int y) {
		return double(at(std::clamp(x, 0, nx - 1), std::clamp(y, 0, ny - 1)));
	};
	for (int y = 0; y < g.ny; y++)
		for (int x = 0; x < g.nx; x++) {
			const int x0 = std::min(x / n, nx - 2), y0 = std::min(y / n, ny - 2);
			double row[4];
			for (int r = 0; r < 4; r++)
				row[r] = curve(value(x0 - 1, y0 + r - 1), value(x0, y0 + r - 1), value(x0 + 1, y0 + r - 1),
					       value(x0 + 2, y0 + r - 1), double(x) / n - x0);
			g.values[qsizetype(y) * g.nx + x] = float(curve(row[0], row[1], row[2], row[3], double(y) / n - y0));
		}
	return g;
}

bool Forecast::has(Field f) const
{
	return std::any_of(times.begin(), times.end(), [f](const Fields &t) { return t.contains(f); });
}

Reading Forecast::read(const QDateTime &when, double lat, double lon) const
{
	const Fields now = times.value(when);
	const auto value = [&](Field f) {
		const auto g = now.constFind(f);
		return g == now.constEnd() ? NAN : g->sample(lat, lon);
	};
	Reading r;
	r.pressure = value(Pressure);
	r.rain = value(Rain);
	r.temperature = value(Temperature);
	r.clouds = value(Clouds);
	r.waves = value(Waves);
	const double east = value(WindEast), north = value(WindNorth);
	r.wind = std::hypot(east, north);
	/* The file says where it blows to. */
	r.from = std::fmod(std::atan2(-east, -north) * 180 / 3.14159265358979 + 360, 360);
	return r;
}

QDateTime Forecast::nearest(const QDateTime &when) const
{
	QDateTime best;
	for (auto t = times.keyBegin(); t != times.keyEnd(); ++t)
		if (!best.isValid() || std::abs(t->secsTo(when)) < std::abs(best.secsTo(when)))
			best = *t;
	return best;
}

Result read(const QByteArray &data, Forecast *out)
{
	*out = {};
	bool newer = false;
	qsizetype total = 0;
	const auto *p = reinterpret_cast<const uchar *>(data.constData());
	qsizetype at = data.indexOf("GRIB");
	while (at >= 0) {
		Bytes start(p + at, data.size() - at);
		const qsizetype length = start.u(5, 3);
		const quint32 edition = start.u(8);
		newer = newer || (start.ok && edition == 2);
		if (!start.ok || edition != 1 || length < 12 || length > data.size() - at) {
			at = data.indexOf("GRIB", at + 4);       /* The next one may be fine. */
			continue;
		}
		readMessage(Bytes(p + at + 8, length - 8), out, &total);
		at = data.indexOf("GRIB", at + length);
	}
	if (!out->times.isEmpty())
		return Result::Ok;
	return newer ? Result::Edition2 : Result::Unreadable;
}

bool isGrib(const QString &name)
{
	return name.endsWith(".grb", Qt::CaseInsensitive) || name.endsWith(".grib", Qt::CaseInsensitive);
}
}
