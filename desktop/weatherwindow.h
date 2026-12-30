/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QComboBox>
#include <QLabel>
#include <QTableWidget>
#include <QWidget>

#include "grib.h"
#include "settings.h"
#include "weathermap.h"

/**
 * A forecast that came by mail, for someone who has never seen a GRIB file: a map,
 * and beside it what the weather will be at one place, hour by hour.
 */
class WeatherWindow : public QWidget {
	Q_OBJECT
public:
	WeatherWindow(const Grib::Forecast &f, const Settings &s, QWidget *parent);
	/** Shows the forecast in @p data, or says why it can't. @p name is the file's. */
	static void open(const QByteArray &data, const QString &name, const Settings &s, QWidget *parent);
	/** Asks for a file first. */
	static void openFile(const Settings &s, QWidget *parent);

private:
	struct Column {
		QString title;
		QString (WeatherWindow::*text)(const Grib::Reading &) const;
	};
	void addLayers();
	void buildTable();
	void goTo(const Propagation::Place &at, const QString &name);
	void goHome();
	void showTime();
	QString about() const;
	QString summary(const Grib::Reading &r) const;

	QString wind(const Grib::Reading &r) const;
	QString rain(const Grib::Reading &r) const;
	QString temperature(const Grib::Reading &r) const;
	QString clouds(const Grib::Reading &r) const;
	QString waves(const Grib::Reading &r) const;
	QString pressure(const Grib::Reading &r) const;

	const Grib::Forecast m_forecast;
	const bool m_miles;
	const QString m_call;
	Propagation::Place m_home, m_spot;
	QString m_name;            /* Of the spot, as in "At your station". */
	QList<Column> m_columns;

	QLabel *m_now = new QLabel, *m_about = new QLabel;
	WeatherMap *m_map = new WeatherMap;
	QComboBox *m_layer = new QComboBox;
	QTableWidget *m_table = new QTableWidget;
	QLabel *m_place = new QLabel;
};
