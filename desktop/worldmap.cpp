/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "worldmap.h"

#include <QDataStream>
#include <QFile>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace {
const QColor kSea("#e8eff7"), kLand("#fbfaf6"), kCoast("#8b9cab"), kBorder("#a3a9ae"), kState("#d3d4d2");
constexpr double kNearest = 60;       /* Zoomed in no further than this many km across half of it. */
}

WorldMap::WorldMap(QWidget *parent) : QWidget(parent)
{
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

void WorldMap::setMiddle(const Propagation::Place &middle)
{
	m_land.clear();
	m_lakes.clear();
	m_coast.clear();
	m_seams.clear();
	m_borders.clear();
	m_states.clear();
	m_projection = Projection(middle);
	if (middle.valid)
		loadOutlines(middle);
	moved();
}

void WorldMap::setReach(double km)
{
	/* A view that someone has chosen stays while the same area is asked for. */
	if (km > 0 && std::abs(km - m_reach) > 1) {
		m_reach = km;
		fit();
	}
}

void WorldMap::lookAt(const QPointF &km)
{
	m_center = km;
	m_fitted = false;
	moved();
}

QList<QRectF> WorldMap::buttons() const
{
	QList<QRectF> l;
	for (const QWidget *b : {m_in, m_out, m_all})
		if (!b->isHidden())
			l << b->geometry();
	return l;
}

/* Text that can be read on top of lines. */
void WorldMap::drawText(QPainter &p, const QPointF &baseline, const QString &text, const QColor &color)
{
	QPainterPath path;
	path.addText(baseline, p.font(), text);
	p.strokePath(path, QPen(QColor(255, 255, 255, 220), 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.fillPath(path, color);
}

/* In short pieces, so that only those in view need drawing. */
void WorldMap::addLine(QList<Line> &to, const QPolygonF &points)
{
	constexpr int kPiece = 60;
	for (int i = 0; i + 1 < points.size(); i += kPiece) {
		const QPolygonF piece = points.mid(i, kPiece + 1);
		to << Line {piece, piece.boundingRect()};
	}
}

/* See tools/build-map-data.py for the file. */
void WorldMap::loadOutlines(const Propagation::Place &home)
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

QPolygonF WorldMap::loadLine(QDataStream &in, int count, bool filled, const Propagation::Place &far,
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

QRectF WorldMap::area() const { return {0, 0, double(width()), double(std::max(1, height() - kLegend))}; }

QPointF WorldMap::toKm(const QPointF &screen) const
{
	return (screen - area().center()) / m_scale + m_center;
}

QPointF WorldMap::toScreen(const QPointF &km) const
{
	return (km - m_center) * m_scale + area().center();
}

void WorldMap::fit()
{
	const double reach = std::clamp(m_reach > 0 ? m_reach : 1600.0, kNearest, Projection::kFarthest);
	m_scale = std::min(area().width(), area().height()) / 2 / (reach * 1.08);
	m_center = {};
	m_fitted = true;
	moved();
}

void WorldMap::zoom(double factor, const QPointF &around)
{
	const double half = std::min(area().width(), area().height()) / 2;
	const double scale = std::clamp(m_scale * factor, half / (Projection::kFarthest * 1.08), half / kNearest);
	const QPointF offset = around - area().center();
	m_center += offset / m_scale - offset / scale;
	m_scale = scale;
	m_fitted = false;
	moved();
}

void WorldMap::moved()
{
	const double away = std::hypot(m_center.x(), m_center.y());
	if (away > Projection::kFarthest)
		m_center *= Projection::kFarthest / away;
	m_background = {};
	m_all->setVisible(!m_fitted);
	update();
}

void WorldMap::resizeEvent(QResizeEvent *)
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

void WorldMap::drawOutlines(QPainter &p) const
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
	p.restore();
	drawUnderLines(p);
	p.save();
	p.setTransform(t, true);
	/* From far away the states are only clutter. */
	if (view.width() < 12000)
		lines(m_states, kState, 1);
	lines(m_borders, kBorder, 1);
	lines(m_coast, kCoast, 1);
	p.restore();
}

void WorldMap::paintEvent(QPaintEvent *)
{
	const double dpr = devicePixelRatioF();
	if (m_background.isNull() || m_background.devicePixelRatio() != dpr) {
		m_background = QPixmap(size() * dpr);
		m_background.setDevicePixelRatio(dpr);
		m_background.fill(QColor("#f4f6f8"));
		QPainter p(&m_background);
		p.setRenderHint(QPainter::Antialiasing);
		drawOutlines(p);
		drawBehind(p);
	}
	QPainter p(this);
	p.drawPixmap(0, 0, m_background);
	p.setRenderHint(QPainter::Antialiasing);
	drawMarks(p);
	p.setRenderHint(QPainter::Antialiasing, false);
	p.setPen(QColor("#c3ccd4"));
	p.setBrush(Qt::NoBrush);
	p.drawRect(rect().adjusted(0, 0, -1, -1));
}

void WorldMap::wheelEvent(QWheelEvent *e)
{
	if (e->angleDelta().y())
		zoom(std::pow(1.0015, e->angleDelta().y()), e->position());
	e->accept();
}

void WorldMap::mousePressEvent(QMouseEvent *e)
{
	if (e->button() != Qt::LeftButton)
		return;
	m_last = e->position();
	m_pressed = m_last;
	m_dragging = false;
}

void WorldMap::mouseMoveEvent(QMouseEvent *e)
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

void WorldMap::mouseReleaseEvent(QMouseEvent *e)
{
	if (e->button() != Qt::LeftButton)
		return;
	unsetCursor();
	if (m_dragging) {
		m_dragging = false;
		return;
	}
	clicked(e->position());
}
