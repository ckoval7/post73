#include "gatewaydialog.h"

#include <QAbstractTableModel>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QSortFilterProxyModel>
#include <QVBoxLayout>

class GatewayModel : public QAbstractTableModel {
public:
	enum { Call, Freq, Bandwidth, Distance, Direction, LastTry, Columns };
	GatewayModel(const GatewayLog *log, const Settings &s, QObject *p)
		: QAbstractTableModel(p), m_log(log), m_settings(s) {}
	void set(const QList<Gateway> &l)
	{
		beginResetModel();
		m_list = l;
		endResetModel();
	}
	const Gateway &at(int r) const { return m_list[r]; }
	int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : int(m_list.size()); }
	int columnCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : Columns; }
	QVariant data(const QModelIndex &i, int role) const override
	{
		const Gateway &g = m_list[i.row()];
		if (role == Qt::DisplayRole) {
			switch (i.column()) {
			case Call: return g.call;
			case Freq: return g.frequency();
			case Bandwidth: return QStringLiteral("%1 Hz").arg(g.bandwidth);
			case Distance: return g.km < 0 ? QString() : m_settings.distance(g.km);
			case Direction: return g.direction();
			case LastTry: return m_log->lastTry(g);
			}
		} else if (role == Qt::UserRole) {
			switch (i.column()) {
			case Call: return g.call;
			case Freq: return g.dialKhz;
			case Bandwidth: return g.bandwidth;
			case Distance: return g.km < 0 ? 1e9 : g.km;
			case Direction: return g.bearing;
			case LastTry: return m_log->lastTry(g);
			}
		} else if (role == Qt::TextAlignmentRole) {
			return align(i.column());
		} else if (role == Qt::FontRole && i.column() == Call) {
			QFont f;
			f.setWeight(QFont::DemiBold);
			return f;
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
		case Call: return GatewayDialog::tr("Gateway");
		case Freq: return GatewayDialog::tr("Dial frequency");
		case Bandwidth: return GatewayDialog::tr("Bandwidth");
		case Distance: return GatewayDialog::tr("Distance");
		case Direction: return GatewayDialog::tr("Direction");
		default: return GatewayDialog::tr("Last try");
		}
	}

private:
	static int align(int c)
	{
		return int((c == Freq || c == Distance ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
	}
	const GatewayLog *m_log;
	Settings m_settings;
	QList<Gateway> m_list;
};

class GatewayFilter : public QSortFilterProxyModel {
public:
	using QSortFilterProxyModel::QSortFilterProxyModel;
	void set(const QString &band, double km)
	{
		m_band = band;
		m_km = km;
		invalidateFilter();
	}

protected:
	bool filterAcceptsRow(int r, const QModelIndex &) const override
	{
		const Gateway &g = static_cast<GatewayModel *>(sourceModel())->at(r);
		return (m_band.isEmpty() || g.band() == m_band) && (m_km <= 0 || (g.km >= 0 && g.km <= m_km));
	}

private:
	QString m_band;
	double m_km = 0;
};

GatewayDialog::GatewayDialog(PatClient *pat, const GatewayLog *log, const Settings &s,
			     bool canConnect, QWidget *parent)
	: QDialog(parent), m_pat(pat), m_modem(s.modemKey()), m_canConnect(canConnect)
{
	setWindowTitle(tr("Find a gateway"));
	resize(860, 540);

	m_band = new QComboBox;
	m_band->addItem(tr("All bands"), QString());
	for (const char *b : {"160", "80", "60", "40", "30", "20", "17", "15", "10"})
		m_band->addItem(tr("%1 meters").arg(b), QString(b));
	m_within = new QComboBox;
	for (int d : {250, 500, 1000, 2000})
		m_within->addItem(s.miles ? tr("%1 miles").arg(d) : tr("%1 km").arg(d),
				  s.miles ? d / 0.621371 : d);
	m_within->addItem(tr("Any distance"), 0);
	m_within->setCurrentIndex(1);
	m_update = new QPushButton(tr("Update list"));
	m_update->setProperty("big", true);
	m_update->setAutoDefault(false);

	auto field = [](const QString &caption, QComboBox *c) {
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
	top->addLayout(field(tr("&Band"), m_band));
	top->addLayout(field(tr("&Within"), m_within));
	top->addStretch();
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
	m_table->sortByColumn(GatewayModel::Distance, Qt::AscendingOrder);
	m_table->verticalHeader()->hide();
	m_table->verticalHeader()->setDefaultSectionSize(38);
	m_table->setTabKeyNavigation(false);
	QHeaderView *h = m_table->horizontalHeader();
	h->setHighlightSections(false);
	h->setSectionResizeMode(QHeaderView::Fixed);
	const int widths[] = {126, 150, 118, 112, 122};
	for (int i = 0; i < 5; i++)
		h->resizeSection(i, widths[i]);
	h->setStretchLastSection(true);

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
	all->addLayout(top);
	all->addWidget(m_table, 1);
	all->addLayout(bottom);

	auto refilter = [this] {
		m_filter->set(m_band->currentData().toString(), m_within->currentData().toDouble());
		selectionChanged();
	};
	connect(m_band, &QComboBox::currentIndexChanged, this, refilter);
	connect(m_within, &QComboBox::currentIndexChanged, this, refilter);
	connect(m_update, &QPushButton::clicked, this, [this] { load(true); });
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(m_ok, &QPushButton::clicked, this, &QDialog::accept);
	connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this,
		[this] { selectionChanged(); });
	connect(m_table, &QTableView::doubleClicked, this, [this] {
		if (m_ok->isEnabled())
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

void GatewayDialog::selectionChanged()
{
	Gateway g;
	const bool on = chosen(&g);
	m_ok->setEnabled(on && m_canConnect);
	if (!on)
		m_note->setText(m_model->rowCount() == 0 ? QString()
				: m_filter->rowCount() == 0
					? tr("No gateway matches. Try another band or a longer distance.")
					: tr("The list shows registered gateways, which may not be on the air."));
	else if (!m_canConnect)
		m_note->setText(tr("Connect the radio first."));
	else
		m_note->setText(tr("The radio tunes to %1 and listens for a clear channel before it calls.")
					.arg(g.frequency()));
}

void GatewayDialog::load(bool download)
{
	m_update->setEnabled(false);
	m_note->setText(tr("Getting the list of gateways\u2026"));
	const QPointer<GatewayDialog> self(this);
	m_pat->gateways(m_modem, download, [self](bool ok, const QByteArray &b) {
		if (!self)
			return;
		self->m_update->setEnabled(true);
		if (!ok) {
			self->m_note->setText(tr("The list could not be downloaded. Check the internet "
						 "connection, then choose Update list."));
			return;
		}
		QList<Gateway> l;
		for (const QJsonValue &v : QJsonDocument::fromJson(b).array())
			l << Gateway::fromPat(v.toObject(), self->m_modem);
		self->m_model->set(l);
		self->selectionChanged();
	});
}

EnterGatewayDialog::EnterGatewayDialog(const QString &modem, quint64 dialHz, QWidget *parent) : QDialog(parent)
{
	m_g.modem = modem;
	setWindowTitle(tr("Enter a station"));
	setMinimumWidth(420);
	auto *call = new QLineEdit;
	auto *freq = new QLineEdit;
	freq->setPlaceholderText(tr("In kHz, for example 7103.5"));
	if (dialHz)
		freq->setText(QString::number(double(dialHz) / 1000.0, 'f', 3));
	auto *bw = new QComboBox;
	for (int w : m_g.ardop() ? QList<int> {200, 500, 1000, 2000} : QList<int> {500, 2300, 2750})
		bw->addItem(tr("%1 Hz").arg(w), w);
	bw->setCurrentIndex(1);
	auto *form = new QFormLayout;
	form->setHorizontalSpacing(16);
	form->setVerticalSpacing(8);
	form->addRow(tr("&Callsign"), call);
	form->addRow(tr("&Dial frequency"), freq);
	form->addRow(tr("&Bandwidth, at most"), bw);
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
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(ok, &QPushButton::clicked, this, [=, this] {
		bool number = false;
		m_g.call = call->text().trimmed().toUpper();
		m_g.dialKhz = freq->text().trimmed().toDouble(&number);
		m_g.bandwidth = bw->currentData().toInt();
		if (!Settings::validCallsign(m_g.call))
			QMessageBox::information(this, windowTitle(), tr("Enter the station's callsign."));
		else if (!number || m_g.dialKhz < 100 || m_g.dialKhz > 60000)
			QMessageBox::information(this, windowTitle(),
						 tr("Enter the dial frequency in kHz, for example 7103.5."));
		else
			accept();
	});
}
