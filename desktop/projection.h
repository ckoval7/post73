/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QPointF>
#include <cmath>

#include "propagation.h"

/**
 * An azimuthal equidistant map: from the middle, every distance and direction is
 * true, so it shows where to point an antenna. Kilometers, x east and y south.
 */
class Projection {
public:
	static constexpr double kEarth = 6371;                      /**< Radius. */
	static constexpr double kFarthest = kEarth * 3.14159265358979;

	Projection() = default;
	explicit Projection(const Propagation::Place &middle)
		: m_lon(rad(middle.lon)), m_sin(std::sin(rad(middle.lat))), m_cos(std::cos(rad(middle.lat))) {}
	QPointF operator()(double lat, double lon) const
	{
		const double s = std::sin(rad(lat)), c = std::cos(rad(lat)), d = rad(lon) - m_lon;
		const double east = c * std::sin(d), north = m_cos * s - m_sin * c * std::cos(d);
		const double across = std::hypot(east, north);
		if (across < 1e-12)
			return {0, m_sin * s + m_cos * c * std::cos(d) > 0 ? 0 : kFarthest};
		const double km = kEarth * std::atan2(across, m_sin * s + m_cos * c * std::cos(d));
		return {km * east / across, -km * north / across};
	}
	static QPointF at(double bearing, double km)
	{
		return {km * std::sin(rad(bearing)), -km * std::cos(rad(bearing))};
	}

private:
	static double rad(double degrees) { return degrees * 3.14159265358979 / 180; }
	double m_lon = 0, m_sin = 0, m_cos = 1;
};
