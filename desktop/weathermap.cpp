/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "weathermap.h"

#include <QImage>
#include <QPainter>
#include <algorithm>
#include <cmath>

namespace {
const QColor kText("#1d2329"), kQuiet("#4a5560"), kChosen("#1b5a9e"), kPressure("#6b4a8a");

struct Stop {
	double value;              /* As in Grib::Reading. */
	QRgb color;
};
/* From nothing much to a lot. */
const QList<Stop> &colorsOf(WeatherLayer l)
{
	static const QList<Stop> wind {{0, 0x00c6dbef}, {4.47, 0xb0c6dbef}, {8.94, 0xc86baed6}, {13.4, 0xc8f2c14e},
				       {17.9, 0xc8e07b39}, {26.8, 0xd0b3372f}};
	static const QList<Stop> rain {{0.1, 0x00c7e3c1}, {0.5, 0xb0c7e3c1}, {2.5, 0xc85aae61}, {7.6, 0xc8f2c14e}, {20, 0xd0b3372f}};
	static const QList<Stop> temperature {{-20, 0xb05e4fa2}, {-10, 0xb03288bd}, {0, 0xb08ccbe0}, {10, 0xb0c9e6a8},
					      {20, 0xb0fee08b}, {30, 0xb8f46d43}, {40, 0xc09e0142}};
	static const QList<Stop> clouds {{0, 0x006f7a85}, {25, 0x306f7a85}, {50, 0x606f7a85}, {75, 0x906f7a85}, {100, 0xc06f7a85}};
	static const QList<Stop> waves {{0, 0x20c6dbef}, {1.22, 0xb0c6dbef}, {2.44, 0xc86baed6}, {3.66, 0xc8f2c14e},
					{6.1, 0xc8e07b39}, {9.14, 0xd0b3372f}};
	static const QList<Stop> none;
	switch (l) {
	case WeatherLayer::Wind: return wind;
	case WeatherLayer::Rain: return rain;
	case WeatherLayer::Temperature: return temperature;
	case WeatherLayer::Clouds: return clouds;
	case WeatherLayer::Waves: return waves;
	default: return none;
	}
}

QRgb colorFor(const QList<Stop> &stops, double v)
{
	if (std::isnan(v) || stops.isEmpty())
		return 0;
	if (v <= stops.first().value)
		return stops.first().color;
	for (int i = 1; i < stops.size(); i++) {
		if (v > stops[i].value)
			continue;
		const QRgb a = stops[i - 1].color, b = stops[i].color;
		const double t = (v - stops[i - 1].value) / (stops[i].value - stops[i - 1].value);
		const auto mix = [t](int from, int to) { return int(std::lround(from + t * (to - from))); };
		return qRgba(mix(qRed(a), qRed(b)), mix(qGreen(a), qGreen(b)), mix(qBlue(a), qBlue(b)), mix(qAlpha(a), qAlpha(b)));
	}
	return stops.last().color;
}

double valueOf(WeatherLayer l, const Grib::Fields &now, const Propagation::Place &at)
{
	const auto sample = [&](Grib::Field f) {
		const auto g = now.constFind(f);
		return g == now.constEnd() ? NAN : g->sample(at.lat, at.lon);
	};
	switch (l) {
	case WeatherLayer::Wind: return std::hypot(sample(Grib::WindEast), sample(Grib::WindNorth));
	case WeatherLayer::Rain: return sample(Grib::Rain);
	case WeatherLayer::Temperature: return sample(Grib::Temperature);
	case WeatherLayer::Clouds: return sample(Grib::Clouds);
	case WeatherLayer::Waves: return sample(Grib::Waves);
	default: return NAN;
	}
}

/* Where the line at a level crosses the edges of the cell with its south west corner at x, y. */
QList<QPointF> cutsIn(const Grib::Grid &g, int x, int y, double level, const Projection &to)
{
	static constexpr int across[] = {0, 1, 1, 0}, up[] = {0, 0, 1, 1};     /* Its corners, in turn. */
	QList<QPointF> cuts;
	for (int i = 0; i < 4; i++) {
		const int j = (i + 1) % 4;
		const double a = g.at(x + across[i], y + up[i]) - level, b = g.at(x + across[j], y + up[j]) - level;
		if ((a < 0) == (b < 0) || std::isnan(a) || std::isnan(b))
			continue;
		const QPointF from = to(g.south + g.dy * (y + up[i]), g.west + g.dx * (x + across[i]));
		const QPointF until = to(g.south + g.dy * (y + up[j]), g.west + g.dx * (x + across[j]));
		cuts << from + (until - from) * (a / (a - b));
	}
	return cuts;
}

/* Straight pieces of the line where g is level, one or two in each cell. */
QList<QLineF> levelLines(const Grib::Grid &g, double level, const Projection &to)
{
	QList<QLineF> out;
	for (int y = 0; y + 1 < g.ny; y++)
		for (int x = 0; x + 1 < g.nx; x++) {
			const QList<QPointF> cuts = cutsIn(g, x, y, level, to);
			if (cuts.size() >= 2)
				out << QLineF(cuts[0], cuts[1]);
			if (cuts.size() == 4)
				out << QLineF(cuts[2], cuts[3]);
		}
	return out;
}

/* Pointing up before it is turned. */
void drawArrow(QPainter &p, const QPointF &at, double degrees)
{
	p.save();
	p.translate(at);
	p.rotate(degrees);
	QPainterPath shaft;
	shaft.moveTo(0, 10);
	shaft.lineTo(0, -4);
	QPolygonF head;
	head << QPointF(0, -11) << QPointF(4.5, -2.5) << QPointF(-4.5, -2.5);
	QPainterPath tip;
	tip.addPolygon(head);
	tip.closeSubpath();
	p.strokePath(shaft, QPen(QColor(255, 255, 255, 190), 4));
	p.strokePath(tip, QPen(QColor(255, 255, 255, 190), 2.5));
	p.strokePath(shaft, QPen(kText, 1.8));
	p.fillPath(tip, kText);
	p.restore();
}
}

WeatherMap::WeatherMap(QWidget *parent) : WorldMap(parent) { setAccessibleName(tr("Weather map")); }

void WeatherMap::setForecast(const Grib::Forecast &f, bool miles)
{
	m_forecast = f;
	m_miles = miles;
	const Grib::Grid g = f.times.first().first();
	m_middle = {(g.south + g.north()) / 2, std::remainder(g.west + g.width() / 2, 360), true};
	setMiddle(m_middle);
	double reach = 0;
	for (double lat : {g.south, m_middle.lat, g.north()})
		for (double lon : {g.west, m_middle.lon}) {
			const QPointF at = projection()(lat, lon);
			reach = std::max({reach, std::abs(at.x()), std::abs(at.y())});
		}
	setReach(reach);
}

void WeatherMap::setHome(const Propagation::Place &home, const QString &call)
{
	m_home = home;
	m_call = call;
	update();
}

void WeatherMap::setTime(const QDateTime &when)
{
	if (when == m_when)
		return;
	m_when = when;
	m_now = m_forecast.times.value(when);
	findIsobars();
	moved();
}

void WeatherMap::setLayer(WeatherLayer layer)
{
	m_layer = layer;
	moved();
}

void WeatherMap::setSpot(const Propagation::Place &spot)
{
	m_spot = spot;
	update();
}

void WeatherMap::findIsobars()
{
	m_isobars.clear();
	const auto found = m_now.constFind(Grib::Pressure);
	if (found == m_now.constEnd())
		return;
	/* Fine enough to look round, but not more work than it is worth. */
	const int n = std::clamp(200 / std::max(found->nx, found->ny), 1, 8);
	const Grib::Grid g = found->finer(n);
	double least = 2000, most = 0;
	for (float v : g.values)
		if (!std::isnan(v)) {
			least = std::min(least, double(v));
			most = std::max(most, double(v));
		}
	least = std::max(least, 850.0);          /* It has never been outside of these. */
	most = std::min(most, 1100.0);
	const int step = most - least < 12 ? 2 : 4;
	for (int mb = int(std::ceil(least / step)) * step; mb <= most; mb += step)
		m_isobars << Isobar {mb, levelLines(g, mb, projection())};
}

void WeatherMap::drawUnderLines(QPainter &p) const
{
	const QList<Stop> &stops = colorsOf(m_layer);
	if (stops.isEmpty())
		return;
	constexpr int kBlock = 4;                /* Pixels. Smoothed between them. */
	QImage image(width() / kBlock + 1, height() / kBlock + 1, QImage::Format_ARGB32);
	for (int y = 0; y < image.height(); y++) {
		auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
		for (int x = 0; x < image.width(); x++) {
			const QPointF km = toKm(QPointF(x + 0.5, y + 0.5) * kBlock);
			line[x] = std::hypot(km.x(), km.y()) > Projection::kFarthest ? 0
				: colorFor(stops, valueOf(m_layer, m_now, projection().place(km)));
		}
	}
	p.save();
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.drawImage(QRectF(0, 0, image.width() * kBlock, image.height() * kBlock), image);
	p.restore();
}

void WeatherMap::drawBehind(QPainter &p) const
{
	drawWind(p);
	drawIsobars(p);
}

void WeatherMap::drawIsobars(QPainter &p) const
{
	QFont f = font();
	f.setPixelSize(12);
	f.setWeight(QFont::DemiBold);
	p.setFont(f);
	const QFontMetricsF m(f);
	const QRectF inside = area().adjusted(30, 20, -60, -20);
	QList<QRectF> taken = buttons();
	for (const Isobar &i : m_isobars) {
		QList<QLineF> shown;
		for (const QLineF &l : i.pieces)
			shown << QLineF(toScreen(l.p1()), toScreen(l.p2()));
		p.setPen(QPen(kPressure, 1.6, Qt::SolidLine, Qt::RoundCap));
		p.drawLines(shown);
		/* One number on each, near the middle of what can be seen of it. */
		shown.removeIf([&inside](const QLineF &l) { return !inside.contains(l.center()); });
		const QString text = QString::number(i.mb);
		for (qsizetype n = 0; n < shown.size(); n++) {
			const QPointF at = shown[(shown.size() / 2 + n) % shown.size()].center();
			const QRectF r(at.x() - m.horizontalAdvance(text) / 2, at.y() - m.height() / 2, m.horizontalAdvance(text), m.height());
			if (std::any_of(taken.begin(), taken.end(), [&](const QRectF &t) { return t.intersects(r); }))
				continue;
			taken << r.adjusted(-20, -10, 20, 10);
			drawText(p, {r.x(), r.y() + m.ascent()}, text, kPressure);
			break;
		}
	}
}

void WeatherMap::drawWind(QPainter &p) const
{
	const auto east = m_now.constFind(Grib::WindEast), north = m_now.constFind(Grib::WindNorth);
	if (east == m_now.constEnd() || north == m_now.constEnd())
		return;
	/* On the points of the grid, on some of them if they are close together, or between
	 * them too if they are far apart. */
	constexpr double kCloseBy = 42;
	const double degree = Projection::kFarthest / 180 * scale();
	const double narrow = degree * std::max(0.1, std::cos(m_middle.lat * M_PI / 180));
	const auto spacing = [](double step, double pixels) {
		while (step * pixels < kCloseBy)
			step *= 2;
		while (step * pixels >= 2 * kCloseBy)
			step /= 2;
		return step;
	};
	const double dy = spacing(east->dy, degree), dx = spacing(east->dx, narrow);
	const QRectF view = area();
	/* Zoomed in, most of the grid is out of view. */
	const double rows = (east->north() - east->south) / dy, columns = east->width() / dx;
	const double middle = projection().place(toKm(view.center())).lat;
	const double reach = std::hypot(view.width(), view.height()) / 2 / degree;
	const int first = std::max(0, int((middle - reach - east->south) / dy));
	const int last = int(std::min(rows + 1e-6, (middle + reach - east->south) / dy));
	for (int y = first; y <= last; y++)
		for (int x = 0; x <= columns + 1e-6; x++) {
			const double lat = east->south + y * dy, lon = east->west + x * dx;
			const QPointF at = projection()(lat, lon), s = toScreen(at);
			if (!view.contains(s))
				continue;
			const double u = east->sample(lat, lon), v = north->sample(lat, lon);
			if (std::isnan(u) || std::isnan(v))
				continue;
			if (std::hypot(u, v) < 0.5) {
				p.setPen(Qt::NoPen);
				p.setBrush(kQuiet);
				p.drawEllipse(s, 2, 2);
				continue;
			}
			/* North isn't quite up away from the middle. */
			const QPointF up = projection()(std::min(lat + 0.01, 90.0), lon) - at;
			const double turned = std::atan2(up.x(), -up.y());
			drawArrow(p, s, (std::atan2(u, v) + turned) * 180 / M_PI);
		}
}

void WeatherMap::drawMarks(QPainter &p) const
{
	QFont f = font();
	f.setPixelSize(12);
	f.setWeight(QFont::DemiBold);
	p.setFont(f);
	if (m_home.valid) {
		const QPointF at = onScreen(m_home);
		p.setPen(QPen(Qt::white, 2));
		p.setBrush(kText);
		p.drawRect(QRectF(at.x() - 5, at.y() - 5, 10, 10));
		drawText(p, at + QPointF(14, 4), m_call, kText);
	}
	if (m_spot.valid) {
		const QPointF at = onScreen(m_spot);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(Qt::white, 5));
		p.drawEllipse(at, 10, 10);
		p.setPen(QPen(kChosen, 2.5));
		p.drawEllipse(at, 10, 10);
	}
	drawLegend(p);
}

void WeatherMap::drawLegend(QPainter &p) const
{
	QFont f = font();
	f.setPixelSize(12);
	p.setFont(f);
	const QFontMetrics m(f);
	const QRect strip(0, height() - kLegend, width(), kLegend);
	p.fillRect(strip, QColor(255, 255, 255, 235));
	p.setPen(QColor("#d5dbe1"));
	p.drawLine(strip.topLeft(), strip.topRight());
	int x = 12;
	const auto text = [&](const QString &t) {
		p.setPen(kQuiet);
		p.drawText(QRect(x, strip.top(), 400, strip.height()), Qt::AlignVCenter, t);
		x += m.horizontalAdvance(t) + 12;
	};

	const auto shown = [this](double v) {
		switch (m_layer) {
		case WeatherLayer::Wind: return QString::number(std::lround(v * (m_miles ? 2.23694 : 3.6)));
		case WeatherLayer::Rain: return m_miles ? QString::number(v / 25.4, 'f', 2) : QString::number(v);
		case WeatherLayer::Temperature: return QString::number(std::lround(m_miles ? v * 9 / 5 + 32 : v));
		case WeatherLayer::Waves: return m_miles ? QString::number(std::lround(v / 0.3048)) : QString::number(v, 'f', 1);
		default: return QString::number(v);
		}
	};
	QString unit;
	switch (m_layer) {
	case WeatherLayer::Wind: unit = m_miles ? tr("mph") : tr("km/h"); break;
	case WeatherLayer::Rain: unit = m_miles ? tr("inches an hour") : tr("mm an hour"); break;
	case WeatherLayer::Temperature: unit = m_miles ? tr("\u00b0F") : tr("\u00b0C"); break;
	case WeatherLayer::Clouds: unit = tr("% of the sky"); break;
	case WeatherLayer::Waves: unit = m_miles ? tr("feet") : tr("m"); break;
	default: break;
	}
	for (const Stop &s : colorsOf(m_layer)) {
		if (qAlpha(s.color) < 0x28)      /* As good as invisible. */
			continue;
		const QRect box(x, strip.center().y() - 6, 14, 13);
		p.fillRect(box, Qt::white);
		p.fillRect(box, QColor::fromRgba(s.color));
		p.setPen(QColor("#a3a9ae"));
		p.setBrush(Qt::NoBrush);
		p.drawRect(box);
		x += 19;
		text(shown(s.value));
	}
	if (!unit.isEmpty())
		text(unit);

	const QString lines = tr("Pressure in mb");
	if (!m_isobars.isEmpty() && x + 50 + m.horizontalAdvance(lines) < width()) {
		x = width() - 12 - m.horizontalAdvance(lines);
		text(lines);
		x = width() - 12 - m.horizontalAdvance(lines) - 28;
		p.setPen(QPen(kPressure, 1.6));
		p.drawLine(x, strip.center().y() + 1, x + 20, strip.center().y() + 1);
	}
}

void WeatherMap::clicked(const QPointF &pos)
{
	if (!area().contains(pos))
		return;
	if (m_home.valid) {
		const QPointF d = onScreen(m_home) - pos;
		if (std::hypot(d.x(), d.y()) <= 11) {
			emit homePicked();
			return;
		}
	}
	const QPointF km = toKm(pos);
	if (std::hypot(km.x(), km.y()) > Projection::kFarthest)
		return;
	const Propagation::Place at = projection().place(km);
	const Grib::Fields &any = m_forecast.times.first();
	const Grib::Grid &g = any.first();
	double east = std::fmod(at.lon - g.west + 720, 360);
	if (at.lat >= g.south && at.lat <= g.north() && east <= g.width())
		emit spotPicked(at.lat, at.lon);
}
