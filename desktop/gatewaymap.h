#pragma once
#include <QList>
#include <QPainterPath>
#include <QPixmap>
#include <QWidget>

#include "projection.h"

class QPainter;
class QToolButton;

/** One dot on the map: a gateway with all its frequencies that are in the list. */
struct MapStation {
	QString call;
	QPointF at;                /**< From Projection. */
	double chance = 0;         /**< The best of its frequencies, 0 if it is off the air. */
	bool favorite = false;
	QString tip;
	int id = 0;                /**< For picked(). */
};

/**
 * Gateways around the station, on outlines that come with the app. The station is
 * in the middle, and distances and directions from there are true.
 */
class GatewayMap : public QWidget {
	Q_OBJECT
public:
	GatewayMap(const QString &call, const QString &locator, bool miles, QWidget *parent = nullptr);
	/** What to show, and how far around: @p km, or 0 for as far as they reach. */
	void setStations(const QList<MapStation> &l, double km);
	void select(int id);       /**< -1 for none. */
	const Projection &projection() const { return m_projection; }
	QSize sizeHint() const override { return {440, 440}; }
	QSize minimumSizeHint() const override { return {260, 260}; }

signals:
	void picked(int id);
	void opened(int id);       /**< Double-clicked. */

protected:
	void paintEvent(QPaintEvent *) override;
	void resizeEvent(QResizeEvent *) override;
	void wheelEvent(QWheelEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void mouseDoubleClickEvent(QMouseEvent *e) override;
	bool event(QEvent *e) override;

private:
	struct Line {
		QPolygonF points;
		QRectF bounds;
	};
	struct Shape {
		QPainterPath path;
		QRectF bounds;
	};
	void loadOutlines(const Propagation::Place &home);
	void fit();
	void zoom(double factor, const QPointF &around);
	void moved();
	QRectF area() const;               /**< All but the legend. */
	QPointF toScreen(const QPointF &km) const;
	QList<int> under(const QPointF &pos) const;
	void drawOutlines(QPainter &p) const;
	void drawRings(QPainter &p) const;
	void drawStations(QPainter &p) const;
	void drawLegend(QPainter &p) const;

	QString m_call;
	bool m_miles;
	Projection m_projection;
	QList<Shape> m_land, m_lakes;
	QList<Line> m_coast, m_seams, m_borders, m_states;

	QList<MapStation> m_stations;      /* The least promising first, so the best are on top. */
	int m_selected = -1;               /* An id. */
	double m_reach = 0;                /* What fit() shows, km. */
	double m_scale = 0.1;              /* Pixels for each km. */
	QPointF m_center;                  /* The km in the middle of the widget. */
	bool m_fitted = true;              /* Nobody has zoomed or moved it. */
	QPixmap m_background;              /* Outlines and rings, until the view changes. */
	QPointF m_pressed, m_last;
	bool m_dragging = false;
	QToolButton *m_in, *m_out, *m_all;
};
