/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QList>
#include <QPainterPath>
#include <QPixmap>
#include <QWidget>

#include "projection.h"

class QDataStream;
class QPainter;
class QToolButton;

/**
 * Coasts, borders and states from outlines that come with the app, to zoom and
 * drag. What is shown on them is up to the maps made from it.
 */
class WorldMap : public QWidget {
	Q_OBJECT
public:
	explicit WorldMap(QWidget *parent = nullptr);
	const Projection &projection() const { return m_projection; }
	QSize sizeHint() const override { return {440, 440}; }
	QSize minimumSizeHint() const override { return {260, 260}; }

protected:
	static constexpr int kLegend = 28;  /**< The height of the strip along the bottom. */

	void setMiddle(const Propagation::Place &middle);
	void setReach(double km);           /**< How far around the middle to show. */
	void lookAt(const QPointF &km);
	void moved();                       /**< Draw all of it again. */
	double scale() const { return m_scale; }   /**< Pixels for each km. */
	QRectF area() const;                /**< All but the legend. */
	QPointF toScreen(const QPointF &km) const;
	QPointF toKm(const QPointF &screen) const;
	QList<QRectF> buttons() const;      /**< Where they cover the map. */
	/** Text that can be read on top of lines. */
	static void drawText(QPainter &p, const QPointF &baseline, const QString &text, const QColor &color);

	virtual void drawUnderLines(QPainter &) const { /* Not every map has any. */ }   /**< On the land and sea, below the lines. */
	virtual void drawBehind(QPainter &) const { /* The same. */ }   /**< On the lines. Kept until the view changes. */
	virtual void drawMarks(QPainter &p) const = 0;     /**< On top, each time. */
	virtual void clicked(const QPointF &pos) = 0;
	void ignoreRelease() { m_dragging = true; }        /**< It is not a click. */

	void paintEvent(QPaintEvent *) override;
	void resizeEvent(QResizeEvent *) override;
	void wheelEvent(QWheelEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;

private:
	struct Line {
		QPolygonF points;
		QRectF bounds;
	};
	static void addLine(QList<Line> &to, const QPolygonF &points);
	void loadOutlines(const Propagation::Place &home);
	/** One line of the file. @p far is opposite the station, and @p aroundFar is whether it goes around that. */
	QPolygonF loadLine(QDataStream &in, int count, bool filled, const Propagation::Place &far,
			   QList<Line> &outline, bool *aroundFar);
	void fit();
	void zoom(double factor, const QPointF &around);
	void drawOutlines(QPainter &p) const;

	Projection m_projection;
	QList<QPainterPath> m_land, m_lakes;
	QList<Line> m_coast, m_seams, m_borders, m_states;
	double m_reach = 0;                /* What fit() shows, km. */
	double m_scale = 0.1;
	QPointF m_center;                  /* The km in the middle of the widget. */
	bool m_fitted = true;              /* Nobody has zoomed or moved it. */
	QPixmap m_background;              /* Kept until the view changes. */
	QPointF m_pressed, m_last;
	bool m_dragging = false;
	QToolButton *m_in, *m_out, *m_all;
};
