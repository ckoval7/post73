/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QColor>
#include <QLineF>

#include "grib.h"
#include "worldmap.h"

/** What the colors can show. */
enum class WeatherLayer { Wind, Rain, Temperature, Clouds, Waves, None };

/** A forecast for one time: colors, arrows for the wind, and lines of equal pressure. */
class WeatherMap : public WorldMap {
	Q_OBJECT
public:
	explicit WeatherMap(QWidget *parent = nullptr);
	/** Call it once, before the rest. */
	void setForecast(const Grib::Forecast &f, bool miles);
	void setHome(const Propagation::Place &home, const QString &call);
	void setTime(const QDateTime &when);
	void setLayer(WeatherLayer layer);
	void setSpot(const Propagation::Place &spot);
	/** The middle of the forecast's area. */
	Propagation::Place middle() const { return m_middle; }

signals:
	void spotPicked(double lat, double lon);
	void homePicked();

protected:
	void drawUnderLines(QPainter &p) const override;
	void drawBehind(QPainter &p) const override;
	void drawMarks(QPainter &p) const override;
	void clicked(const QPointF &pos) override;

private:
	struct Isobar {
		int mb;
		QList<QLineF> pieces;      /* In km. */
	};
	QPointF onScreen(const Propagation::Place &at) const { return toScreen(projection()(at.lat, at.lon)); }
	void findIsobars();
	void drawIsobars(QPainter &p) const;
	void drawWind(QPainter &p) const;
	void drawLegend(QPainter &p) const;

	Grib::Forecast m_forecast;
	Grib::Fields m_now;
	QDateTime m_when;
	bool m_miles = true;
	WeatherLayer m_layer = WeatherLayer::None;
	Propagation::Place m_middle, m_home, m_spot;
	QString m_call;
	QList<Isobar> m_isobars;
};
