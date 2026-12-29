/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "gatewaymap.h"

#include <QDataStream>
#include <QFile>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QSet>
#include <QToolTip>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <functional>

namespace {
const QColor kSea("#e8eff7"), kLand("#fbfaf6"), kCoast("#8b9cab"), kBorder("#a3a9ae"), kState("#d3d4d2"),
	kRing("#a9bccf"), kText("#1d2329"), kQuiet("#4a5560"), kChosen("#1b5a9e");
constexpr double kNearest = 60;       /* Zoomed in no further than this many km across half of it. */
constexpr int kLegend = 28;           /* Its height, along the bottom. */
constexpr double kMilesPerKm = 0.621371;

/* The words in Propagation::words(), as marks. The color gets darker with the
 * chance, and the poor ones are hollow, so it also reads without color. */
enum class Mark { Good, Fair, Poor };
Mark markFor(double chance)
{
	if (chance >= 0.6)
		return Mark::Good;
	return chance >= 0.25 ? Mark::Fair : Mark::Poor;
}

void drawMark(QPainter &p, const QPointF &at, Mark mark, bool favorite)
{
	QPainterPath shape;
	if (favorite) {
		QPolygonF star;
		for (int i = 0; i < 10; i++) {
			const double r = i % 2 ? 3.4 : 8, a = i * M_PI / 5;
			star << at + QPointF(r * std::sin(a), -r * std::cos(a));
		}
		shape.addPolygon(star);
		shape.closeSubpath();
	} else {
		const double r = mark == Mark::Poor ? 3.5 : 4.5;
		shape.addEllipse(at, r, r);
	}
	/* A light edge keeps those that overlap apart. */
	p.strokePath(shape, QPen(Qt::white, mark == Mark::Poor ? 4 : 2.5));
	if (mark == Mark::Poor) {
		p.fillPath(shape, Qt::white);
		p.strokePath(shape, QPen(QColor("#7d8791"), 1.5));
	} else {
		p.fillPath(shape, mark == Mark::Good ? QColor("#174f8c") : QColor("#6a9fd4"));
	}
}

QColor colorOf(MapCall::State s)
{
	switch (s) {
	case MapCall::Connected:
	case MapCall::Done: return QColor("#1e7f4f");
	case MapCall::NoAnswer: return QColor("#b3372f");
	case MapCall::Skipped: return QColor("#4a5560");
	default: return QColor("#b35c00");
	}
}

/* How a call went: a check mark, a cross, or a dash if there was no call. */
void drawResult(QPainter &p, const QPointF &at, MapCall::State state)
{
	p.setPen(QPen(Qt::white, 2));
	p.setBrush(colorOf(state));
	p.drawEllipse(at, 8, 8);
	p.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	if (state == MapCall::Done) {
		p.drawPolyline(QPolygonF() << at + QPointF(-3.5, 0.3) << at + QPointF(-1, 2.8) << at + QPointF(3.6, -2.6));
	} else if (state == MapCall::NoAnswer) {
		p.drawLine(at + QPointF(-2.7, -2.7), at + QPointF(2.7, 2.7));
		p.drawLine(at + QPointF(-2.7, 2.7), at + QPointF(2.7, -2.7));
	} else {
		p.drawLine(at + QPointF(-3.2, 0), at + QPointF(3.2, 0));
	}
}

/* Text that can be read on top of lines. */
void drawText(QPainter &p, const QPointF &baseline, const QString &text, const QColor &color)
{
	QPainterPath path;
	path.addText(baseline, p.font(), text);
	p.strokePath(path, QPen(QColor(255, 255, 255, 220), 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.fillPath(path, color);
}
}

QString placeOf(const Gateway &g) { return g.call + ' ' + g.grid; }

QList<MapStation> mapStations(const QList<ListedGateway> &list, const GatewayLog &log, const Settings &settings,
			      const Projection &p)
{
	QList<MapStation> all;
	QHash<QString, int> found;                     /* Where each is in there. */
	QList<QStringList> channels;
	const QDateTime now = QDateTime::currentDateTime();
	for (const ListedGateway &l : list) {
		const Gateway &g = l.gateway;
		if (g.km < 0)
			continue;
		const auto known = found.constFind(placeOf(g));
		const int at = known == found.constEnd() ? int(all.size()) : *known;
		if (known == found.constEnd()) {
			const Propagation::Place place = Propagation::fromLocator(g.grid);
			MapStation s;
			s.call = g.call;
			s.at = place.valid ? p(place.lat, place.lon) : Projection::at(g.bearing, g.km);
			s.favorite = log.isFavorite(g);
			s.chance = l.chance;
			s.id = l.id;
			s.tip = QStringLiteral("<b>%1</b>, %2, %3").arg(g.call.toHtmlEscaped(),
				settings.distance(g.km), g.direction());
			found[placeOf(g)] = at;
			all << s;
			channels << QStringList();
		} else if (l.chance > all[at].chance) {
			all[at].chance = l.chance;
			all[at].id = l.id;
		}
		channels[at] << GatewayMap::tr("%1, %2").arg(g.frequency(),
			g.openAt(now) ? Propagation::words(l.chance) : GatewayMap::tr("off the air now"));
	}
	for (int i = 0; i < all.size(); i++)
		all[i].tip += "<br>" + channels[i].join("<br>");
	return all;
}

GatewayMap::GatewayMap(QWidget *parent) : QWidget(parent)
{
	setAccessibleName(tr("Map of the gateways in the list"));
	m_tick.setInterval(80);
	connect(&m_tick, &QTimer::timeout, this, [this] {
		m_phase++;
		if (isVisible())
			update();
	});

	auto button = [this](const QString &text, const QString &what) {
		auto *b = new QToolButton(this);
		b->setObjectName("mapButton");
		b->setText(text);
		b->setToolTip(what);
		b->setAccessibleName(what);
		b->setCursor(Qt::ArrowCursor);
		b->setFixedHeight(30);
		return b;
	};
	m_in = button("+", tr("Zoom in"));
	m_out = button("\u2212", tr("Zoom out"));
	m_all = button(tr("Reset"), tr("Show the whole area again"));
	m_in->setFixedWidth(30);
	m_out->setFixedWidth(30);
	connect(m_in, &QToolButton::clicked, this, [this] { zoom(1.6, area().center()); });
	connect(m_out, &QToolButton::clicked, this, [this] { zoom(1 / 1.6, area().center()); });
	connect(m_all, &QToolButton::clicked, this, [this] { fit(); });
	m_all->hide();
}

void GatewayMap::setHome(const QString &call, const QString &locator, bool miles)
{
	m_call = call;
	m_miles = miles;
	if (locator != m_locator) {
		m_locator = locator;
		m_land.clear();
		m_lakes.clear();
		m_coast.clear();
		m_seams.clear();
		m_borders.clear();
		m_states.clear();
		const Propagation::Place home = Propagation::fromLocator(locator);
		m_projection = Projection(home);
		if (home.valid)
			loadOutlines(home);
	}
	moved();
}

/* In short pieces, so that only those in view need drawing. */
void GatewayMap::addLine(QList<Line> &to, const QPolygonF &points)
{
	constexpr int kPiece = 60;
	for (int i = 0; i + 1 < points.size(); i += kPiece) {
		const QPolygonF piece = points.mid(i, kPiece + 1);
		to << Line {piece, piece.boundingRect()};
	}
}

/* See tools/build-map-data.py for the file. */
void GatewayMap::loadOutlines(const Propagation::Place &home)
{
	QFile f(":/map/world.bin");
	if (!f.open(QIODevice::ReadOnly))
		return;
	const QByteArray all = f.readAll();
	QDataStream in(all);
	const Propagation::Place far {-home.lat, home.lon > 0 ? home.lon - 180 : home.lon + 180};

	for (int layer = 0; layer < 4; layer++) {
		const bool filled = layer < 2;
		QList<QPainterPath> &shapes = layer == 0 ? m_land : m_lakes;
		QList<Line> &borders = layer == 2 ? m_borders : m_states;
		QList<Line> &outline = filled ? m_coast : borders;
		quint32 lines = 0;
		in >> lines;
		for (quint32 n = 0; n < lines && in.status() == QDataStream::Ok; n++) {
			quint8 first = 0;
			quint16 count = 0;
			in >> first >> count;
			bool aroundFar = false;
			const QPolygonF points = loadLine(in, count, filled, far, outline, &aroundFar);
			if (!filled)
				continue;
			if (first || shapes.isEmpty())
				shapes << QPainterPath();
			QPainterPath &path = shapes.last();
			path.setFillRule(Qt::OddEvenFill);
			path.addPolygon(points);
			path.closeSubpath();
			/* The point opposite the station becomes the whole edge of the map, so
			 * land around it is what is outside the line, not inside. */
			if (aroundFar)
				path.addEllipse(QPointF(0, 0), Projection::kFarthest, Projection::kFarthest);
		}
	}
}

QPolygonF GatewayMap::loadLine(QDataStream &in, int count, bool filled, const Propagation::Place &far,
			       QList<Line> &outline, bool *aroundFar)
{
	QPolygonF points, run;
	bool runIsSeam = false;
	auto endRun = [&] {
		addLine(runIsSeam ? m_seams : outline, run);
		run.clear();
	};
	quint16 x = 0, y = 0;
	double lat = 0, lon = 0;
	for (int i = 0; i < count; i++) {
		quint16 dx = 0, dy = 0;
		in >> dx >> dy;
		x += dx;
		y += dy;
		const double lon1 = lon, lat1 = lat;
		lon = qint16(x) / 180.0;
		lat = qint16(y) / 180.0;
		if (i == 0) {
			points << m_projection(lat, lon);
			run = points;
			continue;
		}
		/* The data is cut at 180 degrees and along the south pole.
		 * Those edges are not coast. */
		const bool seam = filled && ((std::abs(lon) == 180 && lon == lon1)
					     || (lat < -89.9 && lat1 < -89.9));
		if (seam != runIsSeam) {
			endRun();
			run << points.last();
			runIsSeam = seam;
		}
		/* A long edge follows its parallel or meridian, which is a curve here. */
		const int steps = 1 + int(std::max(std::abs(lon - lon1), std::abs(lat - lat1)) / 2);
		for (int s = 1; s <= steps; s++) {
			const double t = double(s) / steps;
			points << m_projection(lat1 + t * (lat - lat1), lon1 + t * (lon - lon1));
			run << points.last();
		}
		if ((lat > far.lat) != (lat1 > far.lat)
		    && far.lon < lon1 + (far.lat - lat1) / (lat - lat1) * (lon - lon1))
			*aroundFar = !*aroundFar;
	}
	endRun();
	return points;
}

void GatewayMap::setStations(const QList<MapStation> &l, double km)
{
	m_stations = l;
	std::stable_sort(m_stations.begin(), m_stations.end(), [](const MapStation &a, const MapStation &b) {
		return std::make_pair(a.favorite, a.chance) < std::make_pair(b.favorite, b.chance);
	});
	m_within = km;
	updateReach();
	update();
}

void GatewayMap::setCalls(const QList<MapCall> &l)
{
	m_calls = l;
	if (std::any_of(l.begin(), l.end(), [](const MapCall &c) { return c.state == MapCall::Calling; })) {
		if (!m_tick.isActive())
			m_tick.start();
	} else {
		m_tick.stop();
	}
	updateReach();
	update();
}

void GatewayMap::updateReach()
{
	double reach = m_within;
	if (reach <= 0)
		for (const MapStation &s : m_stations)
			reach = std::max(reach, std::hypot(s.at.x(), s.at.y()));
	/* A call always fits in, also to a gateway that is farther away. */
	for (const MapCall &c : m_calls)
		reach = std::max(reach, std::hypot(c.at.x(), c.at.y()));
	/* A view that someone has chosen stays while the same area is asked for. */
	if (reach > 0 && std::abs(reach - m_reach) > 1) {
		m_reach = reach;
		fit();
	}
}

void GatewayMap::select(int id)
{
	if (id == m_selected)
		return;
	m_selected = id;
	for (const MapStation &s : m_stations)
		if (s.id == id && !area().adjusted(20, 20, -20, -20).contains(toScreen(s.at))) {
			m_center = s.at;
			m_fitted = false;
			moved();
		}
	update();
}

QRectF GatewayMap::area() const { return {0, 0, double(width()), double(std::max(1, height() - kLegend))}; }

QPointF GatewayMap::toScreen(const QPointF &km) const
{
	return (km - m_center) * m_scale + area().center();
}

void GatewayMap::fit()
{
	const double reach = std::clamp(m_reach > 0 ? m_reach : 1600.0, kNearest, Projection::kFarthest);
	m_scale = std::min(area().width(), area().height()) / 2 / (reach * 1.08);
	m_center = {};
	m_fitted = true;
	moved();
}

void GatewayMap::zoom(double factor, const QPointF &around)
{
	const double half = std::min(area().width(), area().height()) / 2;
	const double scale = std::clamp(m_scale * factor, half / (Projection::kFarthest * 1.08), half / kNearest);
	const QPointF offset = around - area().center();
	m_center += offset / m_scale - offset / scale;
	m_scale = scale;
	m_fitted = false;
	moved();
}

void GatewayMap::moved()
{
	const double away = std::hypot(m_center.x(), m_center.y());
	if (away > Projection::kFarthest)
		m_center *= Projection::kFarthest / away;
	m_background = {};
	m_all->setVisible(!m_fitted);
	update();
}

void GatewayMap::resizeEvent(QResizeEvent *)
{
	m_in->move(width() - 40, 10);
	m_out->move(width() - 40, 44);
	m_all->adjustSize();
	m_all->move(width() - 46 - m_all->width(), 10);
	if (m_fitted)
		fit();
	else
		moved();
}

void GatewayMap::drawOutlines(QPainter &p) const
{
	QTransform t;
	t.translate(area().center().x(), area().center().y());
	t.scale(m_scale, m_scale);
	t.translate(-m_center.x(), -m_center.y());
	const QRectF view = t.inverted().mapRect(QRectF(rect()));
	auto shapes = [&](const QList<QPainterPath> &l, const QColor &c) {
		for (const QPainterPath &s : l)
			if (s.boundingRect().intersects(view))
				p.fillPath(s, c);
	};
	auto lines = [&](const QList<Line> &l, const QColor &c, double width, Qt::PenStyle style = Qt::SolidLine) {
		QPen pen(c, width, style);
		pen.setCosmetic(true);
		p.setPen(pen);
		/* One that runs straight up or across has bounds without an area. */
		for (const Line &line : l)
			if (line.bounds.adjusted(-1, -1, 1, 1).intersects(view))
				p.drawPolyline(line.points);
	};
	p.save();
	p.setTransform(t, true);
	QPainterPath world;
	world.addEllipse(QPointF(0, 0), Projection::kFarthest, Projection::kFarthest);
	p.fillPath(world, kSea);
	shapes(m_land, kLand);
	lines(m_seams, kLand, 1.5);
	shapes(m_lakes, kSea);
	/* From far away the states are only clutter. */
	if (view.width() < 12000)
		lines(m_states, kState, 1);
	lines(m_borders, kBorder, 1);
	lines(m_coast, kCoast, 1);
	p.restore();
}

void GatewayMap::drawRings(QPainter &p) const
{
	const double unit = m_miles ? 1 / kMilesPerKm : 1;
	const double shown = std::min(area().width(), area().height()) / 2 / m_scale / unit;
	double step = 25;
	for (double s : {50, 125, 250, 500, 1000, 2000, 5000})
		if (s <= shown / 1.9)
			step = s;
	const QPointF home = toScreen({0, 0});
	QFont f = font();
	f.setPixelSize(11);
	p.setFont(f);
	const double corner = std::hypot(width(), height()) + std::hypot(home.x(), home.y());
	for (double d = step; d * unit < Projection::kFarthest && d * unit * m_scale < corner; d += step) {
		const double r = d * unit * m_scale;
		p.setPen(QPen(kRing, 1, Qt::DashLine));
		p.setBrush(Qt::NoBrush);
		p.drawEllipse(home, r, r);
		const QString text = m_miles ? tr("%1 mi").arg(d) : tr("%1 km").arg(d);
		drawText(p, home + QPointF(-p.fontMetrics().horizontalAdvance(text) / 2.0, r - 4), text, kQuiet);
	}
}

void GatewayMap::drawStations(QPainter &p) const
{
	const QPointF home = toScreen({0, 0});
	const MapStation *chosen = nullptr;
	QList<QPointF> at;
	for (const MapStation &s : m_stations) {
		at << toScreen(s.at);
		if (s.id == m_selected)
			chosen = &s;
	}
	if (chosen) {
		p.setPen(QPen(kChosen, 1.5));
		p.drawLine(home, toScreen(chosen->at));
	}
	for (int i = 0; i < m_stations.size(); i++)
		if (&m_stations[i] != chosen)
			drawMark(p, at[i], markFor(m_stations[i].chance), m_stations[i].favorite);
	drawCalls(p);
	p.setPen(QPen(Qt::white, 2));
	p.setBrush(kText);
	p.drawRect(QRectF(home.x() - 5, home.y() - 5, 10, 10));
	if (chosen) {
		const QPointF c = toScreen(chosen->at);
		p.setBrush(Qt::white);
		p.setPen(QPen(kChosen, 2));
		p.drawEllipse(c, 11, 11);
		drawMark(p, c, markFor(chosen->chance), chosen->favorite);
	}
	drawNames(p, at, chosen);
}

/* Beside a dot at c, or above or below it, clear of the other names and dots. Empty if there is
 * no such place, unless it must have one. */
QRectF GatewayMap::freeSpot(const QPointF &c, const QSizeF &size, double gap, bool must, const QList<QRectF> &taken,
			    const QList<QPointF> &at) const
{
	const double w = size.width(), h = size.height();
	QRectF spots[] = {{c.x() + gap, c.y() - h / 2, w, h}, {c.x() - gap - w, c.y() - h / 2, w, h},
				{c.x() - w / 2, c.y() - gap - h, w, h}, {c.x() - w / 2, c.y() + gap, w, h}};
	if (must && c.x() < toScreen({0, 0}).x())            /* Clear of the line to it. */
		std::swap(spots[0], spots[1]);
	QRectF crowded;
	for (const QRectF &r : spots) {
		if (!area().contains(r))
			continue;
		const bool hidden = std::any_of(taken.begin(), taken.end(), [&](const QRectF &t) { return t.intersects(r); })
			|| std::any_of(at.begin(), at.end(), [&](const QPointF &d) {
				   return d != c && r.adjusted(-4, -3, 4, 3).contains(d);
			   });
		if (!hidden)
			return r;
		if (crowded.isNull())
			crowded = r;
	}
	return must ? crowded : QRectF();
}

/* Names where there is room: the chosen one, those called, this station, favorites, then the
 * best. The chosen one and favorites get theirs even where it is crowded. */
void GatewayMap::drawNames(QPainter &p, QList<QPointF> at, const MapStation *chosen) const
{
	const QPointF home = toScreen({0, 0});
	QSet<QString> called;
	for (const MapCall &c : m_calls)
		called << c.call;
	QFont f = font();
	f.setPixelSize(12);
	f.setWeight(QFont::DemiBold);
	p.setFont(f);
	const QFontMetricsF m(f);
	QList<QRectF> taken {QRectF(home.x() - 7, home.y() - 7, 14, 14)};
	for (const QWidget *b : {m_in, m_out, m_all})
		if (!b->isHidden())
			taken << b->geometry();
	for (const MapCall &c : m_calls)
		at << toScreen(c.at);
	auto label = [&](const QPointF &c, const QString &text, const QColor &color, double gap, bool must) {
		const double w = m.horizontalAdvance(text), h = m.height();
		const QRectF free = freeSpot(c, {w, h}, gap, must, taken, at);
		if (free.isNull())
			return;
		taken << free.adjusted(-3, 0, 3, 0);
		drawText(p, {free.x(), free.y() + m.ascent()}, text, color);
	};
	if (chosen)
		label(toScreen(chosen->at), chosen->call, kChosen, 15, true);
	for (auto c = m_calls.rbegin(); c != m_calls.rend(); ++c)      /* The one under way first. */
		label(toScreen(c->at), c->call, colorOf(c->state), 15, c->live());
	label(home, m_call, kText, 10, false);
	for (int i = int(m_stations.size()) - 1; i >= 0; i--)
		if (&m_stations[i] != chosen && area().contains(at[i]) && !called.contains(m_stations[i].call))
			label(at[i], m_stations[i].call, kQuiet, 9, m_stations[i].favorite);
}

/* Lines and marks for the calls, on top of the dots. */
void GatewayMap::drawCalls(QPainter &p) const
{
	const QPointF home = toScreen({0, 0});
	for (const MapCall &c : m_calls) {
		const QPointF at = toScreen(c.at);
		const QColor color = colorOf(c.state);
		if (c.live()) {
			QPen line(color, c.state == MapCall::Next ? 1.5 : 3);
			if (c.state != MapCall::Connected)
				line.setDashPattern(c.state == MapCall::Next ? QList<qreal> {2, 4} : QList<qreal> {4, 3});
			if (c.state == MapCall::Calling)
				line.setDashOffset(-(m_phase % 14) / 2.0);     /* Runs toward the gateway. */
			line.setCapStyle(Qt::FlatCap);
			p.setPen(QPen(QColor(255, 255, 255, 200), line.widthF() + 3));
			p.drawLine(home, at);
			p.setPen(line);
			p.drawLine(home, at);
			if (c.state == MapCall::Calling) {
				const double t = (m_phase % 16) / 16.0;
				QColor fading = color;
				fading.setAlphaF(float(1 - t));
				p.setBrush(Qt::NoBrush);
				p.setPen(QPen(fading, 2));
				p.drawEllipse(at, 9 + 14 * t, 9 + 14 * t);
			}
			p.setPen(QPen(Qt::white, 2));
			p.setBrush(color);
			p.drawEllipse(at, 8, 8);
		} else {
			drawResult(p, at, c.state);
		}
	}
}

void GatewayMap::drawLegend(QPainter &p) const
{
	struct Entry {
		QString text;
		std::function<void(const QPointF &)> draw;
	};
	const auto dot = [&p](Mark mark, bool favorite) {
		return [&p, mark, favorite](const QPointF &at) { drawMark(p, at, mark, favorite); };
	};
	const auto result = [&p](MapCall::State s) {
		return [&p, s](const QPointF &at) { drawResult(p, at, s); };
	};
	const auto have = [this](MapCall::State s) {
		return std::any_of(m_calls.begin(), m_calls.end(), [s](const MapCall &c) { return c.state == s; });
	};
	QList<Entry> rows {{tr("Good now"), dot(Mark::Good, false)}, {tr("Fair"), dot(Mark::Fair, false)},
			   {tr("Poor or off the air"), dot(Mark::Poor, false)}, {tr("Favorite"), dot(Mark::Good, true)}};
	if (have(MapCall::Done))
		rows << Entry {tr("Connected"), result(MapCall::Done)};
	if (have(MapCall::NoAnswer))
		rows << Entry {tr("No answer"), result(MapCall::NoAnswer)};
	if (have(MapCall::Skipped))
		rows << Entry {tr("Not called"), result(MapCall::Skipped)};

	QFont f = font();
	f.setPixelSize(12);
	p.setFont(f);
	const QFontMetrics m(f);
	const int gap = 30;
	const auto length = [&] {
		int w = 10;
		for (const Entry &r : rows)
			w += gap + m.horizontalAdvance(r.text);
		return w;
	};
	if (length() > width())
		rows[2].text = tr("Poor");
	/* The results matter more than the chances. */
	while (length() > width() && rows.size() > 4)
		rows.removeFirst();
	const QRect strip(0, height() - kLegend, width(), kLegend);
	p.fillRect(strip, QColor(255, 255, 255, 225));
	p.setPen(QColor("#d5dbe1"));
	p.drawLine(strip.topLeft(), strip.topRight());
	int x = 14;
	for (const Entry &r : rows) {
		r.draw(QPointF(x, strip.center().y() + 0.5));
		p.setPen(kQuiet);
		p.drawText(QRect(x + 11, strip.top(), 200, strip.height()), Qt::AlignVCenter, r.text);
		x += gap + m.horizontalAdvance(r.text);
	}
}

void GatewayMap::paintEvent(QPaintEvent *)
{
	const double dpr = devicePixelRatioF();
	if (m_background.isNull() || m_background.devicePixelRatio() != dpr) {
		m_background = QPixmap(size() * dpr);
		m_background.setDevicePixelRatio(dpr);
		m_background.fill(QColor("#f4f6f8"));
		QPainter p(&m_background);
		p.setRenderHint(QPainter::Antialiasing);
		drawOutlines(p);
		drawRings(p);
	}
	QPainter p(this);
	p.drawPixmap(0, 0, m_background);
	p.setRenderHint(QPainter::Antialiasing);
	drawStations(p);
	drawLegend(p);
	p.setRenderHint(QPainter::Antialiasing, false);
	p.setPen(QColor("#c3ccd4"));
	p.setBrush(Qt::NoBrush);
	p.drawRect(rect().adjusted(0, 0, -1, -1));
}

/* The nearest first. */
QList<int> GatewayMap::under(const QPointF &pos) const
{
	QList<QPair<double, int>> near;
	for (int i = int(m_stations.size()) - 1; i >= 0; i--) {
		const QPointF d = toScreen(m_stations[i].at) - pos;
		if (const double away = std::hypot(d.x(), d.y()); away <= 11)
			near << qMakePair(away, i);
	}
	std::stable_sort(near.begin(), near.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
	QList<int> out;
	for (const auto &n : near)
		out << n.second;
	return out;
}

void GatewayMap::wheelEvent(QWheelEvent *e)
{
	if (e->angleDelta().y())
		zoom(std::pow(1.0015, e->angleDelta().y()), e->position());
	e->accept();
}

void GatewayMap::mousePressEvent(QMouseEvent *e)
{
	if (e->button() != Qt::LeftButton)
		return;
	m_last = e->position();
	m_pressed = m_last;
	m_dragging = false;
}

void GatewayMap::mouseMoveEvent(QMouseEvent *e)
{
	if (!(e->buttons() & Qt::LeftButton))
		return;
	if (!m_dragging && (e->position() - m_pressed).manhattanLength() < 6)
		return;
	m_dragging = true;
	setCursor(Qt::ClosedHandCursor);
	m_center -= (e->position() - m_last) / m_scale;
	m_last = e->position();
	m_fitted = false;
	moved();
}

void GatewayMap::mouseReleaseEvent(QMouseEvent *e)
{
	if (e->button() != Qt::LeftButton)
		return;
	unsetCursor();
	if (m_dragging) {
		m_dragging = false;
		return;
	}
	const QList<int> hit = under(e->position());
	if (hit.isEmpty())
		return;
	/* Several can share a place. Another click goes to the next one. */
	int next = 0;
	for (int i = 0; i < hit.size(); i++)
		if (m_stations[hit[i]].id == m_selected)
			next = (i + 1) % int(hit.size());
	emit picked(m_stations[hit[next]].id);
}

void GatewayMap::mouseDoubleClickEvent(QMouseEvent *e)
{
	/* The first click has chosen it. The release after this must not choose another. */
	m_dragging = true;
	for (int i : under(e->position()))
		if (m_stations[i].id == m_selected) {
			emit opened(m_selected);
			return;
		}
}

bool GatewayMap::event(QEvent *e)
{
	if (e->type() != QEvent::ToolTip)
		return QWidget::event(e);
	auto *help = static_cast<QHelpEvent *>(e);
	QStringList tips;
	for (const MapCall &c : m_calls)
		if (const QPointF d = toScreen(c.at) - help->pos(); std::hypot(d.x(), d.y()) <= 11)
			tips << QStringLiteral("<b>%1</b>: %2").arg(c.call.toHtmlEscaped(), c.tip.toHtmlEscaped());
	for (int i : under(help->pos())) {
		if (tips.size() == 4) {
			tips << tr("and more. Zoom in to tell them apart.");
			break;
		}
		tips << m_stations[i].tip;
	}
	if (tips.isEmpty())
		QToolTip::hideText();
	else
		QToolTip::showText(help->globalPos(), tips.join("<br>"), this);
	return true;
}
