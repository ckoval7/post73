/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "gatewaydialog.h"

#include <QAbstractTableModel>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QScreen>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QVBoxLayout>

#include "gatewaymap.h"
#include "propagation.h"
#include "uppercase.h"

class GatewayModel : public QAbstractTableModel {
public:
	enum { Star, Call, Freq, Bandwidth, Distance, Direction, Hours, Chance, LastTry, Columns };
	GatewayModel(const GatewayLog *log, const Settings &s, QObject *p)
		: QAbstractTableModel(p), m_log(log), m_settings(s) {}
	void set(const QList<Gateway> &l)
	{
		beginResetModel();
		m_list = l;
		m_chance.clear();
		const QDateTime now = QDateTime::currentDateTime();
		for (const Gateway &g : l)
			m_chance << shownChance(g, now);
		endResetModel();
	}
	void favoritesChanged()
	{
		if (!m_list.isEmpty())
			emit dataChanged(index(0, Star), index(int(m_list.size()) - 1, Star));
	}
	const Gateway &at(int r) const { return m_list[r]; }
	double shownChance(const Gateway &g, const QDateTime &now) const
	{
		if (g.km < 0)
			return -1;
		return g.openAt(now) ? chanceOf(g, m_settings, now) : 0;
	}
	double chance(int r) const { return m_chance[r]; }   /* Below 0 if unknown. */
	int rowCount(const QModelIndex &p = QModelIndex()) const override { return p.isValid() ? 0 : int(m_list.size()); }
	int columnCount(const QModelIndex &p = QModelIndex()) const override { return p.isValid() ? 0 : Columns; }
	QVariant data(const QModelIndex &i, int role) const override
	{
		const Gateway &g = m_list[i.row()];
		const bool star = i.column() == Star;
		switch (role) {
		case Qt::DisplayRole: return shown(i);
		case Qt::UserRole: return sortKey(i);
		case Qt::ToolTipRole: return toolTip(i);
		case Qt::TextAlignmentRole: return align(i.column());
		case Qt::AccessibleTextRole:
			if (star)
				return m_log->isFavorite(g) ? GatewayDialog::tr("Favorite") : GatewayDialog::tr("Not a favorite");
			break;
		case Qt::ForegroundRole:
			if (star)
				return QColor(m_log->isFavorite(g) ? "#a36a00" : "#7d8791");
			if (!g.openAt(QDateTime::currentDateTime()))
				return QColor("#7d8791");
			break;
		case Qt::FontRole:
			if (i.column() == Call) {
				QFont f;
				f.setWeight(QFont::DemiBold);
				return f;
			}
			break;
		default: break;
		}
		return {};
	}
	QVariant headerData(int s, Qt::Orientation o, int role) const override
	{
		if (o != Qt::Horizontal)
			return {};
		if (role == Qt::TextAlignmentRole)
			return align(s);
		if (role != Qt::DisplayRole)
			return {};
		switch (s) {
		case Star: return QString();
		case Call: return GatewayDialog::tr("Gateway");
		case Freq: return m_settings.packet() ? GatewayDialog::tr("Frequency") : GatewayDialog::tr("Dial frequency");
		case Bandwidth: return m_settings.packet() ? GatewayDialog::tr("Speed") : GatewayDialog::tr("Bandwidth");
		case Distance: return GatewayDialog::tr("Distance");
		case Direction: return GatewayDialog::tr("Direction");
		case Hours: return GatewayDialog::tr("On the air");
		case Chance: return GatewayDialog::tr("Chance now");
		default: return GatewayDialog::tr("Last try");
		}
	}

private:
	QVariant shown(const QModelIndex &i) const
	{
		const Gateway &g = m_list[i.row()];
		const double chance = m_chance[i.row()];
		switch (i.column()) {
		case Star: return m_log->isFavorite(g) ? QStringLiteral("\u2605") : QStringLiteral("\u2606");
		case Call: return g.call;
		case Freq: return g.frequency();
		case Bandwidth: return g.width();
		case Distance: return g.km < 0 ? QString() : m_settings.distance(g.km);
		case Direction: return g.direction();
		case Hours: return g.hoursText();
		case Chance: return chance < 0 ? QString() : Propagation::words(chance);
		case LastTry: return m_log->lastTry(g);
		default: return {};
		}
	}
	QVariant sortKey(const QModelIndex &i) const
	{
		const Gateway &g = m_list[i.row()];
		switch (i.column()) {
		case Star: return m_log->isFavorite(g) ? 0 : 1;
		case Call: return g.call;
		case Freq: return g.dialKhz;
		case Bandwidth: return g.bandwidth;
		case Distance: return g.km < 0 ? 1e9 : g.km;
		case Direction: return g.bearing;
		case Hours: return g.hoursText();
		case Chance: return -m_chance[i.row()];      /* Best first. */
		case LastTry: return m_log->lastTry(g);
		default: return {};
		}
	}
	QVariant toolTip(const QModelIndex &i) const
	{
		const Gateway &g = m_list[i.row()];
		switch (i.column()) {
		case Star: return m_log->isFavorite(g) ? GatewayDialog::tr("Remove from favorites")
						       : GatewayDialog::tr("Add to favorites");
		case Chance: return GatewayDialog::tr("Post73 estimates your chances from the band, distance and time of day.");
		case LastTry: return m_log->history(g);
		default: return {};
		}
	}
	static int align(int c)
	{
		if (c == Star)
			return Qt::AlignCenter;
		return int((c == Freq || c == Distance ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
	}
	const GatewayLog *m_log;
	Settings m_settings;
	QList<Gateway> m_list;
	QList<double> m_chance;
};

class GatewayFilter : public QSortFilterProxyModel {
public:
	using QSortFilterProxyModel::QSortFilterProxyModel;
	void set(const QString &band, double km, const GatewayLog *favorites, const QString &call)
	{
		m_call = call;
		m_favorites = favorites;
		m_band = band;
		m_km = km;
		invalidateFilter();
	}

protected:
	bool filterAcceptsRow(int r, const QModelIndex &) const override
	{
		const Gateway &g = static_cast<GatewayModel *>(sourceModel())->at(r);
		if (m_favorites && !m_favorites->isFavorite(g))
			return false;
		/* Someone who types a callsign wants that station, wherever it is. */
		if (!m_call.isEmpty())
			return g.call.contains(m_call, Qt::CaseInsensitive);
		return (m_band.isEmpty() || g.band() == m_band) && (m_km <= 0 || (g.km >= 0 && g.km <= m_km));
	}

private:
	const GatewayLog *m_favorites = nullptr;   /* Set to show only those. */
	QString m_band, m_call;
	double m_km = 0;
};

GatewayDialog::GatewayDialog(PatClient *pat, GatewayLog *log, const Settings &s,
			     const QString &band, QWidget *parent)
	: QDialog(parent), m_pat(pat), m_settings(s), m_log(log), m_here(band)
{
	setWindowTitle(tr("Find a gateway"));
	const QSize room = (parent ? parent->screen() : screen())->availableSize() - QSize(40, 80);
	resize(QSize(s.showMap ? 1540 : 1100, 640).boundedTo(room));

	m_band = new QComboBox;
	m_band->addItem(tr("All bands"), QString());
	for (const QString &b : Gateway::bands(s.modemKey()))
		m_band->addItem(Gateway::bandName(b), b);
	m_within = new QComboBox;
	for (int d : s.packet() ? QList {25, 50, 100, 250} : QList {250, 500, 1000, 2000})
		m_within->addItem(s.miles ? tr("%1 miles").arg(d) : tr("%1 km").arg(d),
				  s.miles ? d / 0.621371 : d);
	m_within->addItem(tr("Any distance"), 0);
	m_within->setCurrentIndex(1);
	m_update = new QPushButton(tr("Update list"));
	m_update->setProperty("big", true);
	m_update->setAutoDefault(false);

	m_onlyFavorites = new QCheckBox(tr("&Favorites only"));
	m_onlyFavorites->setFixedHeight(m_band->sizeHint().height());
	m_showMap = new QCheckBox(tr("Show the &map"));
	m_showMap->setFixedHeight(m_band->sizeHint().height());
	m_showMap->setChecked(s.showMap);
	m_favorite = new QPushButton;
	m_favorite->setProperty("big", true);
	m_favorite->setAutoDefault(false);
	m_favorite->setMinimumWidth(190);

	m_search = new QLineEdit;
	m_search->setValidator(new Uppercase(m_search));
	m_search->setPlaceholderText(tr("Callsign"));
	m_search->setClearButtonEnabled(true);
	m_search->setToolTip(tr("Searches every band and distance"));

	auto field = [](const QString &caption, QWidget *c) {
		c->setFixedWidth(150);
		auto *l = new QVBoxLayout;
		auto *t = new QLabel(caption);
		t->setProperty("role", "caption");
		t->setBuddy(c);
		l->setSpacing(4);
		l->addWidget(t);
		l->addWidget(c);
		return l;
	};
	auto *top = new QHBoxLayout;
	top->setSpacing(14);
	top->addLayout(field(tr("&Search"), m_search));
	top->addLayout(field(tr("&Band"), m_band));
	top->addLayout(field(tr("&Within"), m_within));
	top->addWidget(m_onlyFavorites, 0, Qt::AlignBottom);
	top->addWidget(m_showMap, 0, Qt::AlignBottom);
	top->addStretch();
	top->addWidget(m_favorite, 0, Qt::AlignBottom);
	top->addWidget(m_update, 0, Qt::AlignBottom);

	m_model = new GatewayModel(log, s, this);
	m_filter = new GatewayFilter(this);
	m_filter->setSourceModel(m_model);
	m_filter->setSortRole(Qt::UserRole);
	m_table = new QTableView;
	m_table->setModel(m_filter);
	m_table->setShowGrid(false);
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_table->setSelectionMode(QAbstractItemView::SingleSelection);
	m_table->setSortingEnabled(true);
	m_table->sortByColumn(GatewayModel::Chance, Qt::AscendingOrder);
	m_table->verticalHeader()->hide();
	m_table->verticalHeader()->setDefaultSectionSize(38);
	m_table->setTabKeyNavigation(false);
	QHeaderView *h = m_table->horizontalHeader();
	h->setHighlightSections(false);
	h->setSectionResizeMode(QHeaderView::Fixed);
	const int widths[] = {40, 112, 138, 104, 100, 110, 136, 116};
	for (int i = 0; i < 8; i++)
		h->resizeSection(i, widths[i]);
	h->setStretchLastSection(true);

	m_map = new GatewayMap;
	m_map->setHome(s.callsign, s.locator, s.miles);
	m_map->setVisible(s.showMap);
	auto *both = new QSplitter;
	both->setObjectName("gateways");
	both->setHandleWidth(12);
	both->setChildrenCollapsible(false);
	both->addWidget(m_table);
	both->addWidget(m_map);
	both->setStretchFactor(0, 0);
	both->setStretchFactor(1, 1);
	both->setSizes({1040, 460});

	m_warning = new QWidget;
	m_warning->setObjectName("warning");
	m_warning->setAttribute(Qt::WA_StyledBackground);
	auto *warning = new QHBoxLayout(m_warning);
	warning->setContentsMargins(14, 8, 8, 8);
	warning->setSpacing(10);
	m_why = new QLabel;
	m_why->setWordWrap(true);
	auto *again = new QPushButton(tr("Try again"));
	auto *settings = new QPushButton(tr("Radio settings\u2026"));
	again->setAutoDefault(false);
	settings->setAutoDefault(false);
	warning->addWidget(m_why, 1);
	warning->addWidget(again);
	warning->addWidget(settings);
	connect(again, &QPushButton::clicked, this, &GatewayDialog::tryAgain);
	connect(settings, &QPushButton::clicked, this, &GatewayDialog::settingsWanted);

	m_note = new QLabel;
	m_note->setProperty("role", "caption");
	m_note->setWordWrap(true);
	auto *cancel = new QPushButton(tr("Cancel"));
	cancel->setProperty("big", true);
	cancel->setAutoDefault(false);
	m_ok = new QPushButton(tr("Connect"));
	m_ok->setProperty("big", true);
	m_ok->setProperty("kind", "primary");
	m_ok->setDefault(true);
	auto *bottom = new QHBoxLayout;
	bottom->setSpacing(12);
	bottom->addWidget(m_note, 1);
	bottom->addWidget(cancel);
	bottom->addWidget(m_ok);

	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(20, 16, 20, 16);
	all->setSpacing(12);
	all->addWidget(m_warning);
	all->addLayout(top);
	all->addWidget(both, 1);
	all->addLayout(bottom);

	auto refilter = [this] {
		m_filter->set(m_band->currentData().toString(), m_within->currentData().toDouble(),
			      m_onlyFavorites->isChecked() ? m_log : nullptr, m_search->text().trimmed());
		const bool searching = !m_search->text().trimmed().isEmpty();
		m_band->setEnabled(!searching);
		m_within->setEnabled(!searching);
		if (searching && m_table->selectionModel()->selectedRows().isEmpty())
			m_table->selectRow(0);
		selectionChanged();
		updateMap();
	};
	connect(m_search, &QLineEdit::textChanged, this, refilter);
	connect(m_band, &QComboBox::currentIndexChanged, this, refilter);
	connect(m_within, &QComboBox::currentIndexChanged, this, refilter);
	connect(m_onlyFavorites, &QCheckBox::toggled, this, refilter);
	connect(m_showMap, &QCheckBox::toggled, this, [this](bool on) {
		m_map->setVisible(on);
		emit mapToggled(on);
	});
	connect(m_map, &GatewayMap::picked, this, [this](int row) {
		const QModelIndex i = m_filter->mapFromSource(m_model->index(row, 0));
		m_table->selectRow(i.row());
		m_table->scrollTo(i);
	});
	connect(m_map, &GatewayMap::opened, this, [this] {
		if (m_ok->isEnabled())
			accept();
	});
	connect(m_favorite, &QPushButton::clicked, this, [this] { toggleFavorite(); });
	connect(m_table, &QTableView::clicked, this, [this](const QModelIndex &i) {
		if (i.column() == GatewayModel::Star)
			toggleFavorite();
	});
	m_update->setVisible(s.modem != Settings::Modem::Data2G);   /* There is no list to get. */
	connect(m_update, &QPushButton::clicked, this, [this] { load(true); });
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(m_ok, &QPushButton::clicked, this, &QDialog::accept);
	connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this,
		[this] { selectionChanged(); });
	connect(m_table, &QTableView::doubleClicked, this, [this](const QModelIndex &i) {
		if (m_ok->isEnabled() && i.column() != GatewayModel::Star)
			accept();
	});
	refilter();
	load(false);
}

bool GatewayDialog::chosen(Gateway *g) const
{
	const QModelIndexList rows = m_table->selectionModel()->selectedRows();
	if (rows.isEmpty())
		return false;
	*g = m_model->at(m_filter->mapToSource(rows.first()).row());
	return true;
}

void GatewayDialog::setRadio(bool canConnect, const QString &why)
{
	m_canConnect = canConnect;
	const QString down = m_settings.packet() ? tr("<b>Dire Wolf isn't running.</b> %1")
						 : tr("<b>The radio isn't connected.</b> %1");
	m_why->setText(why.isEmpty() ? tr("<b>Getting ready\u2026</b>") : down.arg(why.toHtmlEscaped()));
	m_warning->setVisible(!canConnect);
	/* A message about the list itself stays. */
	if (m_model->rowCount() > 0)
		selectionChanged();
	else
		m_ok->setEnabled(false);
}

void GatewayDialog::toggleFavorite()
{
	Gateway g;
	if (!chosen(&g))
		return;
	m_log->setFavorite(g, !m_log->isFavorite(g));
	m_model->favoritesChanged();
	selectionChanged();
	updateMap();
}

void GatewayDialog::updateMap()
{
	QList<ListedGateway> rows;
	for (int r = 0; r < m_filter->rowCount(); r++) {
		const int row = m_filter->mapToSource(m_filter->index(r, 0)).row();
		rows << ListedGateway {m_model->at(row), std::max(0.0, m_model->chance(row)), row};
	}
	const QList<MapStation> all = mapStations(rows, *m_log, m_settings, m_map->projection());
	m_dots.clear();
	for (const MapStation &s : all)
		m_dots[placeOf(m_model->at(s.id))] = s.id;
	/* Someone who types a callsign searches everywhere. */
	m_map->setStations(all, m_search->text().trimmed().isEmpty() ? m_within->currentData().toDouble() : 0);
	Gateway g;
	m_map->select(chosen(&g) ? m_dots.value(placeOf(g), -1) : -1);
}

/* About the list itself, for when no gateway is selected. */
QString GatewayDialog::listNote() const
{
	if (m_model->rowCount() == 0)
		return m_settings.modem != Settings::Modem::Data2G ? QString()
			: tr("No Winlink gateways use Data2G yet. To call another station that does, "
			     "use Radio > Enter a station.");
	if (m_filter->rowCount() > 0)
		return tr("This list includes registered gateways even when they're off the air.");
	if (m_onlyFavorites->isChecked())
		return tr("No favorites match. Clear Favorites only, select a gateway and choose Add to favorites.");
	if (!m_search->text().trimmed().isEmpty())
		return tr("That callsign isn't on the gateway list. To call another station, "
			  "use Radio > Enter a station.");
	return tr("No gateways match. Try another band or increase the distance.");
}

void GatewayDialog::selectionChanged()
{
	Gateway g;
	const bool on = chosen(&g);
	m_map->select(on ? m_dots.value(placeOf(g), -1) : -1);
	m_favorite->setEnabled(on);
	m_favorite->setText(on && m_log->isFavorite(g) ? tr("Remove from favorites") : tr("Add to favorites"));
	m_ok->setEnabled(on && m_canConnect);
	if (!on)
		m_note->setText(listNote());
	else if (!m_canConnect)
		m_note->setText((m_settings.packet() ? tr("You can call %1 once Dire Wolf is running.")
						     : tr("You can call %1 once the radio is connected.")).arg(g.call));
	else if (!g.openAt(QDateTime::currentDateTime()))
		m_note->setText(tr("%1 is usually off the air at this hour.").arg(g.call));
	else if (g.packet())
		m_note->setText(tr("Tune your radio to %1 FM yourself. Post73 can't tune it for packet.").arg(g.frequency()));
	else
		m_note->setText(tr("Post73 tunes the radio to %1 and listens for a clear channel before calling.")
					.arg(g.frequency()));
}

void GatewayDialog::load(bool download)
{
	m_update->setEnabled(false);
	m_note->setText(tr("Getting the list of gateways\u2026"));
	const QPointer<GatewayDialog> self(this);
	m_pat->gateways(m_settings.modemKey(), download, [self](bool ok, const QByteArray &b) {
		if (!self)
			return;
		self->m_update->setEnabled(true);
		if (ok)
			self->showList(b);
		else
			self->m_note->setText(tr("Couldn't get the gateway list. Check your internet "
						 "connection, then choose Update list."));
	});
}

void GatewayDialog::showList(const QByteArray &fromPat)
{
	m_model->set(Gateway::listFromPat(fromPat, m_settings));
	/* Start with the band the radio is on, if it has any. */
	const int here = m_here.isEmpty() ? -1 : m_band->findData(m_here);
	m_here.clear();
	if (here > 0) {
		m_band->setCurrentIndex(here);
		if (m_filter->rowCount() == 0)
			m_band->setCurrentIndex(0);
	}
	m_table->selectRow(0);         /* The best chance, unless sorted otherwise. */
	updateMap();
	selectionChanged();
}

EnterGatewayDialog::EnterGatewayDialog(const Settings &s, quint64 dialHz, QWidget *parent) : QDialog(parent)
{
	const bool packet = s.packet();
	m_g.modem = s.modemKey();
	setWindowTitle(tr("Enter a station"));
	setMinimumWidth(420);
	auto *call = new QLineEdit;
	call->setValidator(new Uppercase(call));
	auto *freq = new QLineEdit;
	freq->setPlaceholderText(packet ? tr("In kHz, for example 145010") : tr("In kHz, for example 7103.5"));
	if (dialHz)
		freq->setText(QString::number(double(dialHz) / 1000.0, 'f', 3));
	auto *bw = new QComboBox;
	QList widths {500, 2300, 2750};
	if (m_g.ardop())
		widths = {200, 500, 1000, 2000};
	else if (s.modem == Settings::Modem::Data2G)
		widths = {500, 2300};            /* Its 2750 is the same as 2300. */
	for (int w : std::as_const(widths))
		bw->addItem(tr("%1 Hz").arg(w), w);
	bw->setCurrentIndex(1);
	if (packet) {
		bw->clear();
		bw->addItem(tr("%1 baud").arg(s.packetBaud), s.packetBaud);
	}
	auto *form = new QFormLayout;
	form->setHorizontalSpacing(16);
	form->setVerticalSpacing(8);
	form->addRow(tr("&Callsign"), call);
	form->addRow(packet ? tr("&Frequency") : tr("&Dial frequency"), freq);
	if (!packet)
		form->addRow(tr("&Bandwidth limit"), bw);
	auto *ok = new QPushButton(tr("Use this station"));
	ok->setProperty("kind", "primary");
	ok->setDefault(true);
	auto *cancel = new QPushButton(tr("Cancel"));
	auto *buttons = new QHBoxLayout;
	buttons->addStretch();
	buttons->addWidget(cancel);
	buttons->addWidget(ok);
	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(22, 18, 22, 18);
	all->setSpacing(14);
	all->addLayout(form);
	all->addLayout(buttons);
	bw->setParent(this);            /* Packet has no row for it. */
	bw->setVisible(!packet);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(ok, &QPushButton::clicked, this, [this, call, freq, bw, packet] {
		bool number = false;
		m_g.call = call->text().trimmed().toUpper();
		m_g.dialKhz = freq->text().trimmed().toDouble(&number);
		m_g.bandwidth = bw->currentData().toInt();
		if (!Settings::validCallsign(m_g.call))
			QMessageBox::information(this, windowTitle(), tr("Enter the station's callsign."));
		else if (!number || m_g.dialKhz < 100 || m_g.dialKhz > (packet ? 1300000 : 60000))
			QMessageBox::information(this, windowTitle(),
						 packet ? tr("Enter the frequency in kHz, for example 145010.")
							: tr("Enter the dial frequency in kHz, for example 7103.5."));
		else
			accept();
	});
}
