/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QList>
#include <QTimer>

#include "gateways.h"
#include "worldmap.h"

/** One dot on the map: a gateway with all its frequencies that are in the list. */
struct MapStation {
	QString call;
	QPointF at;                /**< From Projection. */
	double chance = 0;         /**< The best of its frequencies, 0 if it is off the air. */
	bool favorite = false;
	QString tip;
	int id = 0;                /**< For picked(). */
};

/** A row of a list of gateways. */
struct ListedGateway {
	Gateway gateway;
	double chance = 0;         /**< 0 if it is off the air. */
	int id = 0;                /**< The dot gets the one of the best row. */
};
/** One gateway can be listed at more than one place. Each has a dot. */
QString placeOf(const Gateway &g);
/** The dots for @p list, each with all of its frequencies. */
QList<MapStation> mapStations(const QList<ListedGateway> &list, const GatewayLog &log, const Settings &s,
			      const Projection &p);

/** A call that is under way, or how one went. */
struct MapCall {
	enum State { Next, Calling, Connected, Done, NoAnswer, Skipped };
	QString call;
	QPointF at;
	State state = Next;
	QString tip;
	bool live() const { return state <= Connected; }
};

/**
 * Gateways around the station, on outlines that come with the app. The station is
 * in the middle, and distances and directions from there are true.
 */
class GatewayMap : public WorldMap {
	Q_OBJECT
public:
	explicit GatewayMap(QWidget *parent = nullptr);
	/** Whose map it is. Call it before the rest. */
	void setHome(const QString &call, const QString &locator, bool miles);
	/** What to show, and how far around: @p km, or 0 for as far as they reach. */
	void setStations(const QList<MapStation> &l, double km);
	void select(int id);       /**< -1 for none. */
	void setCalls(const QList<MapCall> &l);

signals:
	void picked(int id);
	void opened(int id);       /**< Double-clicked. */

protected:
	void drawBehind(QPainter &p) const override;   /**< The rings. */
	void drawMarks(QPainter &p) const override;
	void clicked(const QPointF &pos) override;
	void mouseDoubleClickEvent(QMouseEvent *e) override;
	bool event(QEvent *e) override;

private:
	void updateReach();
	QList<int> under(const QPointF &pos) const;
	void drawStations(QPainter &p) const;
	QRectF freeSpot(const QPointF &c, const QSizeF &size, double gap, bool must, const QList<QRectF> &taken,
			const QList<QPointF> &at) const;
	/** @p at is where each of m_stations is drawn. */
	void drawNames(QPainter &p, QList<QPointF> at, const MapStation *chosen) const;
	void drawCalls(QPainter &p) const;
	void drawLegend(QPainter &p) const;

	QString m_call, m_locator;
	bool m_miles = true;

	QList<MapStation> m_stations;      /* The least promising first, so the best are on top. */
	int m_selected = -1;               /* An id. */
	QList<MapCall> m_calls;
	QTimer m_tick;                     /* Moves the line while calling. */
	int m_phase = 0;
	double m_within = 0;               /* As given to setStations(). */
};
