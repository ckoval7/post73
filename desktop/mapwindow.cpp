/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "mapwindow.h"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QPointer>
#include <QSettings>
#include <QVBoxLayout>
#include <algorithm>

/* The choice in the band list that follows the radio. */
static const QString FollowRadio = QStringLiteral("radio");

MapWindow::MapWindow(PatClient *pat, const GatewayLog *log) : m_pat(pat), m_log(log)
{
	setObjectName("mapWindow");
	setWindowTitle(tr("Gateway map"));
	setAttribute(Qt::WA_QuitOnClose, false);     /* It is not the main window. */
	setMinimumSize(420, 420);
	resize(720, 720);

	m_status = new QLabel;
	m_status->setObjectName("mapStatus");
	m_status->setTextFormat(Qt::PlainText);
	m_status->setWordWrap(true);
	m_detail = new QLabel;
	m_detail->setProperty("role", "caption");
	m_detail->setTextFormat(Qt::PlainText);
	m_map = new GatewayMap;

	m_band = new QComboBox;
	m_band->setAccessibleName(tr("Band"));
	m_band->setSizeAdjustPolicy(QComboBox::AdjustToContents);
	m_band->setToolTip(tr("Choose \"Radio's band\" and the map changes bands when your radio does"));
	listBands();
	m_within = new QComboBox;
	m_within->setAccessibleName(tr("Within"));
	m_top = new QCheckBox(tr("&Keep on top"));
	m_top->setToolTip(tr("Keep the map in front of other windows"));

	auto *bottom = new QHBoxLayout;
	bottom->setSpacing(12);
	bottom->addWidget(m_band);
	bottom->addWidget(m_within);
	bottom->addStretch();
	bottom->addWidget(m_top);
	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(14, 10, 14, 12);
	all->setSpacing(4);
	all->addWidget(m_status);
	all->addWidget(m_detail);
	all->addSpacing(4);
	all->addWidget(m_map, 1);
	all->addSpacing(6);
	all->addLayout(bottom);

	const QSettings saved(Files::path("window.ini"), QSettings::IniFormat);
	restoreGeometry(saved.value("map").toByteArray());
	m_band->setCurrentIndex(std::max(0, m_band->findData(saved.value("mapBandChoice", FollowRadio).toString())));
	m_top->setChecked(saved.value("mapOnTop").toBool());
	setWindowFlag(Qt::WindowStaysOnTopHint, m_top->isChecked());

	connect(m_band, &QComboBox::currentIndexChanged, this, &MapWindow::showStations);
	connect(m_within, &QComboBox::currentIndexChanged, this, &MapWindow::showStations);
	connect(m_top, &QCheckBox::toggled, this, [this](bool on) {
		const QRect place = geometry();      /* Changing the flag closes the window for a moment. */
		setWindowFlag(Qt::WindowStaysOnTopHint, on);
		setGeometry(place);
		show();
	});
	connect(m_pat, &PatClient::readyChanged, this, [this](bool ready) {
		if (ready)
			reload();
	});
	/* The chances, and who is off the air, change with the time of day. */
	m_age.setInterval(5 * 60 * 1000);
	connect(&m_age, &QTimer::timeout, this, [this] {
		if (isVisible())
			showStations();
	});
	m_age.start();
}

void MapWindow::useSettings(const Settings &s)
{
	const bool otherList = !m_haveSettings || s.modemKey() != m_settings.modemKey()
			       || s.locator != m_settings.locator;
	const bool otherUnits = !m_haveSettings || s.miles != m_settings.miles;
	if (otherList) {
		m_list.clear();
		m_request++;
	}
	m_settings = s;
	if (otherList)
		listBands();
	if (otherUnits) {
		const QSignalBlocker quiet(m_within);
		const int before = m_haveSettings ? m_within->currentIndex()
			: QSettings(Files::path("window.ini"), QSettings::IniFormat).value("mapWithin", 2).toInt();
		m_within->clear();
		for (int d : {250, 500, 1000, 2000})
			m_within->addItem(s.miles ? tr("Within %1 miles").arg(d) : tr("Within %1 km").arg(d),
					  s.miles ? d / 0.621371 : d);
		m_within->addItem(tr("Any distance"), 0);
		m_within->setCurrentIndex(qBound(0, before, m_within->count() - 1));
	}
	m_haveSettings = true;
	if (!isVisible())
		return;                      /* showEvent() does it. */
	m_map->setHome(s.callsign, s.locator, s.miles);
	showStations();
	if (otherList)
		reload();
}

void MapWindow::listBands()
{
	const QSignalBlocker quiet(m_band);
	const QString before = m_band->count() ? m_band->currentData().toString() : QString(FollowRadio);
	m_band->clear();
	m_band->addItem(QString(), FollowRadio);
	nameRadioBand();
	m_band->addItem(tr("All bands"), QString());
	for (const QString &b : Gateway::bands(m_settings.modemKey()))
		m_band->addItem(Gateway::bandName(b), b);
	m_band->setCurrentIndex(std::max(0, m_band->findData(before)));
}

void MapWindow::nameRadioBand()
{
	m_band->setItemText(m_band->findData(FollowRadio),
			    m_radioBand.isEmpty() ? tr("Radio's band") : tr("Radio's band (%1)").arg(Gateway::bandName(m_radioBand)));
}

void MapWindow::setFrequency(quint64 hz)
{
	if (!hz && !m_settings.packet())
		return;                      /* Out of touch with the radio. It's likely where it was. */
	Gateway here;
	here.dialKhz = double(hz) / 1000;
	const QString band = here.band();
	if (band == m_radioBand)
		return;
	m_radioBand = band;
	nameRadioBand();
	if (m_band->currentData().toString() == FollowRadio)
		showStations();
}

void MapWindow::reload()
{
	if (!isVisible() || !m_pat->ready())
		return;
	const quint64 request = ++m_request;
	const QPointer<MapWindow> self(this);
	m_pat->gateways(m_settings.modemKey(), false, [self, request](bool ok, const QByteArray &list) {
		if (!self || request != self->m_request)
			return;
		if (ok)
			self->m_list = Gateway::listFromPat(list, self->m_settings);
		self->showStations();
	});
}

void MapWindow::showStations()
{
	if (!isVisible())
		return;
	QString band = m_band->currentData().toString();
	if (band == FollowRadio)
		band = m_radioBand;
	const double within = m_within->currentData().toDouble();
	const QDateTime now = QDateTime::currentDateTime();
	QList<ListedGateway> shown;
	for (const Gateway &g : m_list)
		if ((band.isEmpty() || g.band() == band) && g.km >= 0 && (within <= 0 || g.km <= within))
			shown << ListedGateway {g, g.openAt(now) ? chanceOf(g, m_settings, now) : 0, 0};
	m_map->setStations(mapStations(shown, *m_log, m_settings, m_map->projection()), within);
	showCalls();
}

/* The list knows best where a station is. A recent gateway comes with a distance and
 * a direction. Someone who calls here comes with a callsign only. */
QPointF MapWindow::position(const Gateway &g, bool *known) const
{
	const auto place = [this](const Gateway &l) {
		const Propagation::Place at = Propagation::fromLocator(l.grid);
		return at.valid ? m_map->projection()(at.lat, at.lon) : Projection::at(l.bearing, l.km);
	};
	*known = true;
	for (const Gateway &l : m_list)
		if (l.km >= 0 && l.call.compare(g.call, Qt::CaseInsensitive) == 0)
			return place(l);
	if (g.km >= 0)
		return place(g);
	const QString base = g.call.section('-', 0, 0);
	for (const Gateway &l : m_list)
		if (l.km >= 0 && l.call.section('-', 0, 0).compare(base, Qt::CaseInsensitive) == 0)
			return place(l);
	*known = false;
	return {};
}

void MapWindow::setSession(Phase phase, const Gateway &with, const QString &text)
{
	/* A new run starts with a clean map. */
	if (m_phase == Phase::Idle && phase != Phase::Idle)
		m_calls.clear();
	const bool same = phase == m_phase && text == m_text && with.key() == m_with.key();
	m_phase = phase;
	m_with = with;
	m_text = text;
	if (!same)
		showCalls();
}

void MapWindow::finished(const Gateway &g, Result result)
{
	m_calls << Call {g, result, QDateTime::currentDateTime()};
	showCalls();
}

/* How the last run went, for when nothing is going on. */
QString MapWindow::summary() const
{
	if (m_calls.isEmpty())
		return tr("Not in a session");
	const Call &last = m_calls.last();
	const QString time = last.at.toString("HH:mm");
	switch (last.result) {
	case Result::Connected: return tr("Last session was with %1, ended at %2").arg(last.gateway.call, time);
	case Result::Stopped: return tr("You stopped the call to %1 at %2").arg(last.gateway.call, time);
	case Result::Failed: return tr("Couldn't start the call to %1 at %2").arg(last.gateway.call, time);
	default: break;
	}
	if (m_calls.size() > 1)
		return tr("None of the %1 gateways answered, as of %2").arg(m_calls.size()).arg(time);
	if (last.result == Result::Busy)
		return tr("Skipped %1 at %2 because the channel stayed busy").arg(last.gateway.call, time);
	return tr("%1 didn't answer at %2").arg(last.gateway.call, time);
}

void MapWindow::showCalls()
{
	if (!isVisible())
		return;
	QList<MapCall> marks;
	auto add = [&](const Gateway &g, MapCall::State state, const QString &tip) {
		bool known = false;
		const QPointF at = position(g, &known);
		if (!known)
			return false;
		/* Only the latest at each station. */
		marks.removeIf([&g](const MapCall &m) { return m.call == g.call; });
		marks << MapCall {g.call, at, state, tip};
		return true;
	};
	for (const Call &c : m_calls) {
		const QString time = c.at.toString("HH:mm");
		switch (c.result) {
		case Result::Connected: add(c.gateway, MapCall::Done, tr("Connected, ended at %1").arg(time)); break;
		case Result::NoAnswer: add(c.gateway, MapCall::NoAnswer, tr("No answer at %1").arg(time)); break;
		case Result::Busy: add(c.gateway, MapCall::Skipped, tr("Skipped at %1 because the channel stayed busy").arg(time)); break;
		case Result::Failed: add(c.gateway, MapCall::Skipped, tr("Couldn't start the call at %1").arg(time)); break;
		case Result::Stopped: break;
		}
	}
	bool placed = true;
	if (m_phase != Phase::Idle && !m_with.call.isEmpty()) {
		MapCall::State state = MapCall::Next;
		if (m_phase == Phase::Calling)
			state = MapCall::Calling;
		else if (m_phase == Phase::Connected)
			state = MapCall::Connected;
		placed = add(m_with, state, m_text);
	}
	m_map->setCalls(marks);

	const bool idle = m_phase == Phase::Idle;
	m_status->setText(idle && m_text.isEmpty() ? summary() : m_text);
	QStringList detail;
	if (!idle && m_with.dialKhz > 0)
		detail << m_with.frequency();
	if (!idle && m_with.km >= 0)
		detail << m_settings.distance(m_with.km) << m_with.direction();
	if (!placed)
		detail << tr("%1 isn't on the map because it isn't on the gateway list").arg(m_with.call);
	if (detail.isEmpty() && m_settings.modem == Settings::Modem::Data2G)
		detail << tr("No Winlink gateways use Data2G yet");
	else if (detail.isEmpty() && m_list.isEmpty())
		detail << (m_pat->ready() ? tr("The gateway list is empty. Choose Update list in Radio > Find a gateway.")
					  : tr("Waiting for the gateway list\u2026"));
	m_detail->setText(detail.join(QStringLiteral("  \u00b7  ")));
}

void MapWindow::showEvent(QShowEvent *e)
{
	QWidget::showEvent(e);
	if (e->spontaneous() || !m_haveSettings)
		return;
	m_map->setHome(m_settings.callsign, m_settings.locator, m_settings.miles);
	showStations();
	reload();
}

void MapWindow::open()
{
	show();
	setWindowState(windowState() & ~Qt::WindowMinimized);
	raise();
	activateWindow();
}

void MapWindow::restore()
{
	if (!QSettings(Files::path("window.ini"), QSettings::IniFormat).value("mapOpen").toBool())
		return;
	setAttribute(Qt::WA_ShowWithoutActivating);
	show();
	setAttribute(Qt::WA_ShowWithoutActivating, false);
}

void MapWindow::remember() const
{
	QSettings saved(Files::path("window.ini"), QSettings::IniFormat);
	saved.setValue("map", saveGeometry());
	saved.setValue("mapBandChoice", m_band->currentData());
	saved.setValue("mapWithin", m_within->currentIndex());
	saved.setValue("mapOnTop", m_top->isChecked());
}

void MapWindow::closeEvent(QCloseEvent *e)
{
	remember();
	QWidget::closeEvent(e);
}

void MapWindow::quit()
{
	QSettings(Files::path("window.ini"), QSettings::IniFormat).setValue("mapOpen", isVisible());
	if (isVisible())
		close();
}
