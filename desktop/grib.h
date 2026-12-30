/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QMap>
#include <cmath>

/**
 * Weather forecasts from GRIB files, as Saildocs sends them: edition 1, on a grid
 * of latitude and longitude, with simple packing. Other fields are left out.
 */
namespace Grib {
enum Field { Pressure, WindEast, WindNorth, Rain, Temperature, Clouds, Waves };

/** One field at one time. NaN is where there is no value, such as waves on land. */
struct Grid {
	int nx = 0, ny = 0;
	double south = 0, west = 0, dy = 1, dx = 1;     /**< Degrees. */
	QList<float> values;                            /**< West to east, from the south up. */

	float at(int x, int y) const { return values[qsizetype(y) * nx + x]; }
	/** Between the points around it. NaN outside. */
	double sample(double lat, double lon) const;
	/** The same area with @p n steps for each one, bent smoothly for drawing lines. */
	Grid finer(int n) const;
	double north() const { return south + dy * (ny - 1); }
	double width() const { return dx * (nx - 1); }
};

/** The weather at one place and time, NaN where unknown. */
struct Reading {
	double wind = NAN;         /**< m/s. */
	double from = NAN;         /**< Where the wind comes from, degrees. */
	double pressure = NAN;     /**< mb. */
	double rain = NAN;         /**< mm of water an hour. Snow counts too. */
	double temperature = NAN;  /**< Celsius. */
	double clouds = NAN;       /**< %. */
	double waves = NAN;        /**< m. */
};

using Fields = QMap<Field, Grid>;

struct Forecast {
	QDateTime run;             /**< When the model started. */
	bool noaa = false;
	QMap<QDateTime, Fields> times;

	bool has(Field f) const;
	Reading read(const QDateTime &when, double lat, double lon) const;
	/** The time closest to @p when. */
	QDateTime nearest(const QDateTime &when) const;
};

enum class Result { Ok, Edition2, Unreadable };
/** @p data came over the air from a stranger, so nothing in it is trusted. */
Result read(const QByteArray &data, Forecast *out);

/** Whether an attachment is one, by its name. */
bool isGrib(const QString &name);
}
