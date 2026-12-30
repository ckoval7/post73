/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "weatherwindow.h"

#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "problem.h"

namespace {
constexpr qint64 kLargest = 50 * 1024 * 1024;     /* Bytes in a file to open. */

QString shortTime(const QDateTime &t) { return t.toLocalTime().toString("ddd HH:mm"); }

QString compass(double degrees)
{
	static const char *const names[] = {QT_TRANSLATE_NOOP("WeatherWindow", "N"), QT_TRANSLATE_NOOP("WeatherWindow", "NE"),
		QT_TRANSLATE_NOOP("WeatherWindow", "E"), QT_TRANSLATE_NOOP("WeatherWindow", "SE"),
		QT_TRANSLATE_NOOP("WeatherWindow", "S"), QT_TRANSLATE_NOOP("WeatherWindow", "SW"),
		QT_TRANSLATE_NOOP("WeatherWindow", "W"), QT_TRANSLATE_NOOP("WeatherWindow", "NW")};
	return WeatherWindow::tr(names[std::lround(degrees / 45) % 8]);
}

QString unknown() { return QStringLiteral("\u2013"); }
}

WeatherWindow::WeatherWindow(const Grib::Forecast &f, const Settings &s, QWidget *parent)
	: QWidget(parent, Qt::Window), m_forecast(f), m_miles(s.miles), m_call(s.callsign)
{
	setObjectName("weatherWindow");
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(tr("Weather map"));
	setMinimumSize(700, 440);
	resize(1120, 680);

	m_now->setObjectName("mapStatus");
	m_now->setTextFormat(Qt::PlainText);
	m_now->setWordWrap(true);
	m_about->setProperty("role", "caption");
	m_about->setTextFormat(Qt::PlainText);
	m_about->setWordWrap(true);
	m_about->setText(about());
	m_place->setTextFormat(Qt::PlainText);
	auto *hint = new QLabel(tr("Choose a time to see it on the map. Click the map for the forecast at another place. "
				   "Arrows point the way the wind is blowing."));
	hint->setProperty("role", "caption");
	hint->setWordWrap(true);

	m_map->setForecast(f, m_miles);
	const Propagation::Place home = Propagation::fromLocator(s.locator);
	const Grib::Grid area = f.times.first().first();
	const double east = std::fmod(home.lon - area.west + 720, 360);
	if (home.valid && home.lat >= area.south && home.lat <= area.north() && east <= area.width())
		m_home = home;
	m_map->setHome(m_home, m_call);
	addLayers();
	buildTable();

	auto *pick = new QHBoxLayout;
	auto *colors = new QLabel(tr("&Colors show"));
	colors->setBuddy(m_layer);
	pick->addWidget(colors);
	pick->addWidget(m_layer, 1);
	auto *side = new QVBoxLayout;
	side->setSpacing(8);
	side->addLayout(pick);
	side->addWidget(m_place);
	side->addWidget(m_table, 1);
	side->addWidget(hint);
	auto *middle = new QHBoxLayout;
	middle->setSpacing(14);
	middle->addWidget(m_map, 3);
	middle->addLayout(side, 2);
	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(14, 10, 14, 12);
	all->setSpacing(4);
	all->addWidget(m_now);
	all->addWidget(m_about);
	all->addSpacing(6);
	all->addLayout(middle, 1);

	connect(m_layer, &QComboBox::currentIndexChanged, this,
		[this] { m_map->setLayer(WeatherLayer(m_layer->currentData().toInt())); });
	connect(m_table, &QTableWidget::itemSelectionChanged, this, &WeatherWindow::showTime);
	connect(m_map, &WeatherMap::homePicked, this, &WeatherWindow::goHome);
	connect(m_map, &WeatherMap::spotPicked, this, [this](double lat, double lon) {
		goTo({lat, lon, true}, tr("At %1\u00b0 %2, %3\u00b0 %4").arg(std::abs(lat), 0, 'f', 1).arg(lat < 0 ? tr("S") : tr("N"))
				.arg(std::abs(lon), 0, 'f', 1).arg(lon < 0 ? tr("W") : tr("E")));
	});
	m_map->setLayer(WeatherLayer(m_layer->currentData().toInt()));
	goHome();
	const QList<QDateTime> times = m_forecast.times.keys();
	m_table->selectRow(int(times.indexOf(m_forecast.nearest(QDateTime::currentDateTimeUtc()))));
	m_table->setFocus();
	/* All of the columns fit in, unless there are many. */
	m_table->resizeColumnsToContents();
	m_table->setMinimumWidth(std::clamp(m_table->horizontalHeader()->length() + 24, 340, 560));
}

void WeatherWindow::open(const QByteArray &data, const QString &name, const Settings &s, QWidget *parent)
{
	Grib::Forecast f;
	switch (Grib::read(data, &f)) {
	case Grib::Result::Ok: {
		auto *w = new WeatherWindow(f, s, parent);
		w->setWindowTitle(tr("Weather map: %1").arg(name));
		w->show();
		break;
	}
	case Grib::Result::Edition2:
		showProblem(parent, tr("%1 is in the GRIB 2 format, which Post73 can't read. Try opening it in XyGrib.").arg(name), {});
		break;
	case Grib::Result::Unreadable:
		showProblem(parent, tr("Couldn't find a forecast in %1. If it's a weather file, try opening it in XyGrib.").arg(name), {});
		break;
	}
}

void WeatherWindow::openFile(const Settings &s, QWidget *parent)
{
	QSettings saved(Files::path("window.ini"), QSettings::IniFormat);
	const QString folder = saved.value("weatherFolder",
		QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)).toString();
	const QString path = QFileDialog::getOpenFileName(parent, tr("Open a weather file"), folder,
		tr("Weather files (*.grb *.grib *.grb1 *.grib1)") + ";;" + tr("All files (*)"));
	if (path.isEmpty())
		return;
	const QString name = QFileInfo(path).fileName();
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly)) {
		showProblem(parent, tr("Couldn't open %1.").arg(name), f.errorString().toUtf8());
		return;
	}
	saved.setValue("weatherFolder", QFileInfo(path).absolutePath());
	if (f.size() > kLargest) {
		showProblem(parent, tr("%1 is too big for Post73 to open. Try a file with a smaller area or fewer days.").arg(name), {});
		return;
	}
	open(f.readAll(), name, s, parent);
}

void WeatherWindow::addLayers()
{
	const auto add = [this](bool have, const QString &name, WeatherLayer l) {
		if (have)
			m_layer->addItem(name, int(l));
	};
	using L = WeatherLayer;
	add(m_forecast.has(Grib::WindEast) && m_forecast.has(Grib::WindNorth), tr("Wind speed"), L::Wind);
	add(m_forecast.has(Grib::Rain), tr("Rain or snow"), L::Rain);
	add(m_forecast.has(Grib::Temperature), tr("Temperature"), L::Temperature);
	add(m_forecast.has(Grib::Clouds), tr("Clouds"), L::Clouds);
	add(m_forecast.has(Grib::Waves), tr("Wave height"), L::Waves);
	add(true, tr("Nothing"), L::None);
}

void WeatherWindow::buildTable()
{
	const auto add = [this](Grib::Field f, const QString &title, auto text) {
		if (m_forecast.has(f))
			m_columns << Column {title, text};
	};
	add(Grib::WindEast, tr("Wind from"), &WeatherWindow::wind);
	add(Grib::Rain, tr("Rain, snow"), &WeatherWindow::rain);
	add(Grib::Temperature, tr("Temp."), &WeatherWindow::temperature);
	add(Grib::Clouds, tr("Clouds"), &WeatherWindow::clouds);
	add(Grib::Waves, tr("Waves"), &WeatherWindow::waves);
	add(Grib::Pressure, tr("Pressure"), &WeatherWindow::pressure);

	QStringList titles {tr("Time")};
	for (const Column &c : std::as_const(m_columns))
		titles << c.title;
	m_table->setColumnCount(int(titles.size()));
	m_table->setHorizontalHeaderLabels(titles);
	m_table->setRowCount(int(m_forecast.times.size()));
	m_table->setAccessibleName(tr("Forecast by time"));
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_table->setSelectionMode(QAbstractItemView::SingleSelection);
	m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_table->setShowGrid(false);
	m_table->setTabKeyNavigation(false);
	m_table->verticalHeader()->hide();
	m_table->verticalHeader()->setDefaultSectionSize(32);
	m_table->horizontalHeader()->setHighlightSections(false);
	m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setStretchLastSection(true);
}

QString WeatherWindow::about() const
{
	QString text = m_forecast.noaa ? tr("From NOAA's computer model, run %1.") : tr("From a computer model, run %1.");
	text = text.arg(m_forecast.run.toLocalTime().toString("ddd MMM d, HH:mm"));
	if (m_forecast.times.lastKey() < QDateTime::currentDateTimeUtc())
		text += ' ' + tr("This forecast has run out, so request a new one.");
	return text + ' ' + tr("No forecaster has checked it, so check your local forecast and warnings too. "
			       "Times are your computer's local time.");
}

void WeatherWindow::goHome()
{
	if (m_home.valid)
		goTo(m_home, tr("At your station"));
	else
		goTo(m_map->middle(), tr("In the middle of the map"));
}

void WeatherWindow::goTo(const Propagation::Place &at, const QString &name)
{
	m_spot = at;
	m_name = name;
	m_map->setSpot(at);
	m_place->setText(name);
	int row = 0;
	for (auto t = m_forecast.times.keyBegin(); t != m_forecast.times.keyEnd(); ++t, row++) {
		const Grib::Reading r = m_forecast.read(*t, at.lat, at.lon);
		m_table->setItem(row, 0, new QTableWidgetItem(shortTime(*t)));
		for (int c = 0; c < m_columns.size(); c++)
			m_table->setItem(row, c + 1, new QTableWidgetItem((this->*m_columns[c].text)(r)));
	}
	showTime();
}

void WeatherWindow::showTime()
{
	const int row = m_table->currentRow();
	if (row < 0)
		return;
	const QDateTime when = m_forecast.times.keys().at(row);
	m_map->setTime(when);
	m_now->setText(tr("%1, %2: %3").arg(m_name, shortTime(when), summary(m_forecast.read(when, m_spot.lat, m_spot.lon))));
}

/* In words, for the line at the top. */
QString WeatherWindow::summary(const Grib::Reading &r) const
{
	QStringList parts;
	if (!std::isnan(r.wind))
		parts << (r.wind < 0.5 ? tr("no wind") : tr("wind from the %1").arg(wind(r)));
	if (!std::isnan(r.rain)) {
		QString what = tr("rain or snow");
		if (r.temperature < 0)           /* Neither if it is unknown. */
			what = tr("snow");
		else if (r.temperature > 5)
			what = tr("rain");
		parts << (r.rain < 0.1 ? tr("no rain or snow") : tr("%1 %2").arg(rain(r).toLower(), what));
	}
	if (!std::isnan(r.temperature))
		parts << temperature(r);
	if (!std::isnan(r.clouds))
		parts << tr("%1 clouds").arg(clouds(r));
	if (!std::isnan(r.waves))
		parts << tr("%1 waves").arg(waves(r));
	if (!std::isnan(r.pressure))
		parts << tr("pressure %1").arg(pressure(r));
	return parts.isEmpty() ? tr("nothing in the file") : parts.join(", ");
}

QString WeatherWindow::wind(const Grib::Reading &r) const
{
	if (std::isnan(r.wind))
		return unknown();
	if (r.wind < 0.5)
		return tr("Calm");
	return m_miles ? tr("%1 at %2 mph").arg(compass(r.from)).arg(std::lround(r.wind * 2.23694))
		       : tr("%1 at %2 km/h").arg(compass(r.from)).arg(std::lround(r.wind * 3.6));
}

/* The usual limits between light, moderate and heavy rain. */
QString WeatherWindow::rain(const Grib::Reading &r) const
{
	if (std::isnan(r.rain))
		return unknown();
	if (r.rain < 0.1)
		return tr("None");
	if (r.rain < 2.5)
		return tr("Light");
	return r.rain < 7.6 ? tr("Moderate") : tr("Heavy");
}

QString WeatherWindow::temperature(const Grib::Reading &r) const
{
	if (std::isnan(r.temperature))
		return unknown();
	return m_miles ? tr("%1 \u00b0F").arg(std::lround(r.temperature * 9 / 5 + 32)) : tr("%1 \u00b0C").arg(std::lround(r.temperature));
}

QString WeatherWindow::clouds(const Grib::Reading &r) const
{
	return std::isnan(r.clouds) ? unknown() : tr("%1%").arg(std::lround(r.clouds));
}

QString WeatherWindow::waves(const Grib::Reading &r) const
{
	if (std::isnan(r.waves))
		return unknown();
	return m_miles ? tr("%1 ft").arg(std::lround(r.waves / 0.3048)) : tr("%1 m").arg(r.waves, 0, 'f', 1);
}

QString WeatherWindow::pressure(const Grib::Reading &r) const
{
	return std::isnan(r.pressure) ? unknown() : tr("%1 mb").arg(std::lround(r.pressure));
}
