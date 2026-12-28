/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "requestdialog.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QRegularExpression>
#include <QVBoxLayout>
#include <cmath>

namespace {
/* From Winlink's catalog. Its complete list comes by mail, as LIST. */
const struct { const char *name, *about; } kBulletins[] = {
	{"PROP_3DAY", QT_TRANSLATE_NOOP("RequestDialog", "Propagation forecast for three days")},
	{"PROP_WWV", QT_TRANSLATE_NOOP("RequestDialog", "Solar and geomagnetic report, as on WWV")},
	{"WL2K_USERS", QT_TRANSLATE_NOOP("RequestDialog", "Winlink users near you")},
	{"PUB_ARDOP", QT_TRANSLATE_NOOP("RequestDialog", "Public gateways with ARDOP")},
	{"PUB_VARA", QT_TRANSLATE_NOOP("RequestDialog", "Public gateways with VARA")},
	{"PUB_PACTOR", QT_TRANSLATE_NOOP("RequestDialog", "Public gateways with PACTOR")},
	{"LIST", QT_TRANSLATE_NOOP("RequestDialog", "The names of all bulletins (long)")},
};
const struct { const char *name, *what; bool on; } kWeather[] = {
	{QT_TRANSLATE_NOOP("RequestDialog", "Wind"), "WIND", true},
	{QT_TRANSLATE_NOOP("RequestDialog", "Pressure"), "PRMSL", true},
	{QT_TRANSLATE_NOOP("RequestDialog", "Rain"), "RAIN", false},
	{QT_TRANSLATE_NOOP("RequestDialog", "Temperature"), "AIRTMP", false},
	{QT_TRANSLATE_NOOP("RequestDialog", "Clouds"), "CLOUDS", false},
	{QT_TRANSLATE_NOOP("RequestDialog", "Waves"), "WAVES", false},
};

QString degrees(double v, char plus, char minus)
{
	return QString::number(std::abs(v), 'f', 4) + QChar(0xb0) + ' ' + QLatin1Char(v < 0 ? minus : plus);
}

QLabel *caption(const QString &text)
{
	auto *l = new QLabel(text);
	l->setProperty("role", "caption");
	l->setWordWrap(true);
	return l;
}
}

bool parsePlace(const QString &text, double *lat, double *lon)
{
	static const QRegularExpression grid("^[A-Ra-r]{2}[0-9]{2}([A-Xa-x]{2})?$"),
		pair("^([+-]?\\d+(?:\\.\\d+)?)\\s*[, ]\\s*([+-]?\\d+(?:\\.\\d+)?)$");
	const QString t = text.trimmed();
	if (const auto m = pair.match(t); m.hasMatch()) {
		*lat = m.captured(1).toDouble();
		*lon = m.captured(2).toDouble();
		return std::abs(*lat) <= 90 && std::abs(*lon) <= 180;
	}
	if (!grid.match(t).hasMatch())
		return false;
	const QByteArray g = t.toUpper().toLatin1();
	*lon = (g[0] - 'A') * 20 - 180 + (g[2] - '0') * 2;
	*lat = (g[1] - 'A') * 10 - 90 + (g[3] - '0');
	/* The middle of the square. */
	*lon += g.size() > 4 ? (g[4] - 'A' + 0.5) / 12 : 1;
	*lat += g.size() > 4 ? (g[5] - 'A' + 0.5) / 24 : 0.5;
	return true;
}

QString RequestDialog::gribRequest(double lat, double lon, int reach, const QString &spacing, int days,
				   const QStringList &what)
{
	const auto ns = [](int v) { return QString::number(std::abs(v)) + (v < 0 ? 'S' : 'N'); };
	const auto ew = [](int v) {
		v = (v + 540) % 360 - 180;
		return QString::number(std::abs(v)) + (v < 0 ? 'W' : 'E');
	};
	const int y = int(std::lround(lat)), x = int(std::lround(lon));
	/* A degree of longitude is shorter away from the equator. */
	const int wide = qMin(90, int(std::lround(reach / qMax(0.2, std::cos(lat * M_PI / 180)))));
	return QStringLiteral("send gfs:%1,%2,%3,%4|%5,%5|0,6..%6|%7")
		.arg(ns(qMin(90, y + reach)), ns(qMax(-90, y - reach)), ew(x - wide), ew(x + wide), spacing)
		.arg(days * 24).arg(what.join(','));
}

RequestDialog::RequestDialog(const Settings &s, QWidget *parent) : QDialog(parent)
{
	setWindowTitle(tr("Request weather and bulletins"));
	resize(600, 520);

	auto *weather = new QWidget;
	m_grid = new QLineEdit(s.locator);
	m_grid->setToolTip(tr("A grid square, or latitude and longitude such as 47.61, -122.33"));
	m_area = new QComboBox;
	for (int d : {3, 5, 10, 20})
		m_area->addItem(tr("%1 each way").arg(s.distance(d * 111)), d);
	m_area->setCurrentIndex(1);
	m_spacing = new QComboBox;
	m_spacing->addItem(tr("Fine, every half degree"), "0.5");
	m_spacing->addItem(tr("Normal, every degree"), "1");
	m_spacing->addItem(tr("Coarse, every 2 degrees"), "2");
	m_spacing->setCurrentIndex(1);
	m_days = new QComboBox;
	for (int d : {1, 2, 3, 5})
		m_days->addItem(d == 1 ? tr("1 day") : tr("%1 days").arg(d), d);
	m_days->setCurrentIndex(1);
	auto *what = new QGridLayout;
	int n = 0;
	for (const auto &w : kWeather) {
		auto *c = new QCheckBox(tr(w.name));
		c->setProperty("what", QLatin1String(w.what));
		c->setChecked(w.on);
		connect(c, &QCheckBox::toggled, this, &RequestDialog::enable);
		what->addWidget(c, n / 3, n % 3);
		m_what << c;
		n++;
	}
	auto *f = new QFormLayout(weather);
	f->setContentsMargins(16, 16, 16, 16);
	f->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	f->setHorizontalSpacing(14);
	f->setVerticalSpacing(10);
	f->addRow(tr("&Center"), m_grid);
	f->addRow(tr("&Area"), m_area);
	f->addRow(tr("&Detail"), m_spacing);
	f->addRow(tr("&Forecast for"), m_days);
	f->addRow(tr("Show"), what);
	f->addRow(caption(tr("Saildocs sends a GRIB file. Open it in a GRIB viewer such as XyGrib to see the weather map. "
			     "A wider area, finer detail or more days will increase the file size.")));

	auto *bulletins = new QWidget;
	m_bulletins = new QTableWidget(0, 2);
	m_bulletins->setHorizontalHeaderLabels({tr("Name"), tr("What it is")});
	m_bulletins->setAccessibleName(tr("Bulletins"));
	m_bulletins->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
	m_bulletins->horizontalHeader()->resizeSection(0, 190);
	m_bulletins->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
	m_bulletins->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	m_bulletins->verticalHeader()->hide();
	m_bulletins->verticalHeader()->setDefaultSectionSize(34);
	m_bulletins->setShowGrid(false);
	m_bulletins->setSelectionMode(QAbstractItemView::NoSelection);
	m_bulletins->setEditTriggers(QAbstractItemView::NoEditTriggers);
	for (const auto &b : kBulletins)
		addBulletin(QLatin1String(b.name), tr(b.about), false);
	for (const QJsonValue &v : Files::read(Files::path("bulletins.json")).array())
		addBulletin(v.toString(), tr("Added by you"), false);
	connect(m_bulletins, &QTableWidget::itemChanged, this, &RequestDialog::enable);
	m_name = new QLineEdit;
	m_name->setPlaceholderText(tr("Another bulletin's name"));
	auto *add = new QPushButton(tr("Add"));
	add->setAutoDefault(false);
	auto put = [this] {
		const QString name = m_name->text().trimmed().toUpper();
		static const QRegularExpression ok("^[A-Z0-9_.-]{2,40}$");
		if (!ok.match(name).hasMatch())
			return;
		m_name->clear();
		if (const auto l = m_bulletins->findItems(name, Qt::MatchFixedString); !l.isEmpty()) {
			l.first()->setCheckState(Qt::Checked);
			return;
		}
		addBulletin(name, tr("Added by you"), true);
		QJsonArray a = Files::read(Files::path("bulletins.json")).array();
		a << name;
		Files::write(Files::path("bulletins.json"), QJsonDocument(a));
		enable();
	};
	connect(add, &QPushButton::clicked, this, put);
	auto *other = new QHBoxLayout;
	other->addWidget(m_name, 1);
	other->addWidget(add);
	auto *b = new QVBoxLayout(bulletins);
	b->setContentsMargins(16, 16, 16, 16);
	b->setSpacing(10);
	b->addWidget(m_bulletins, 1);
	b->addLayout(other);
	b->addWidget(caption(tr("Winlink sends each bulletin in a separate message. For a list of all bulletins, "
				"including local weather, request LIST.")));

	m_tabs = new QTabWidget;
	m_tabs->addTab(weather, tr("Weather map"));
	m_tabs->addTab(bulletins, tr("Bulletins"));
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
	m_ok = buttons->addButton(tr("Put in outbox"), QDialogButtonBox::AcceptRole);
	m_ok->setProperty("kind", "primary");
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(20, 16, 20, 16);
	all->setSpacing(12);
	all->addWidget(m_tabs, 1);
	all->addWidget(buttons);
	connect(m_tabs, &QTabWidget::currentChanged, this, &RequestDialog::enable);
	connect(m_grid, &QLineEdit::textChanged, this, &RequestDialog::enable);
	enable();
}

void RequestDialog::addBulletin(const QString &name, const QString &about, bool on)
{
	const QSignalBlocker quiet(m_bulletins);
	const int r = m_bulletins->rowCount();
	m_bulletins->insertRow(r);
	auto *i = new QTableWidgetItem(name);
	i->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
	i->setCheckState(on ? Qt::Checked : Qt::Unchecked);
	m_bulletins->setItem(r, 0, i);
	auto *a = new QTableWidgetItem(about);
	a->setFlags(Qt::ItemIsEnabled);
	m_bulletins->setItem(r, 1, a);
	m_bulletins->scrollToItem(i);
}

void RequestDialog::enable() { m_ok->setEnabled(!message().body.isEmpty()); }

MailMessage RequestDialog::message() const
{
	MailMessage m;
	if (m_tabs->currentIndex() == 0) {
		double lat, lon;
		QStringList what;
		for (const QCheckBox *c : m_what)
			if (c->isChecked())
				what << c->property("what").toString();
		if (what.isEmpty() || !parsePlace(m_grid->text(), &lat, &lon))
			return m;
		m.to = QStringList {"query@saildocs.com"};
		m.subject = tr("Weather map request");
		m.body = gribRequest(lat, lon, m_area->currentData().toInt(), m_spacing->currentData().toString(),
				     m_days->currentData().toInt(), what);
		return m;
	}
	QStringList names;
	for (int r = 0; r < m_bulletins->rowCount(); r++)
		if (m_bulletins->item(r, 0)->checkState() == Qt::Checked)
			names << m_bulletins->item(r, 0)->text();
	m.to = QStringList {"INQUIRY"};
	m.subject = "REQUEST";
	m.body = names.join('\n');
	return m;
}

PositionDialog::PositionDialog(const Settings &s, QWidget *parent) : QDialog(parent)
{
	setWindowTitle(tr("Send position report"));
	setMinimumWidth(500);
	m_where = new QLineEdit(s.locator);
	m_where->setToolTip(tr("A grid square, or latitude and longitude such as 47.61, -122.33"));
	m_comment = new QLineEdit;
	m_comment->setMaxLength(80);
	m_comment->setPlaceholderText(tr("Optional"));
	m_shown = caption({});
	auto *f = new QFormLayout;
	f->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	f->setHorizontalSpacing(14);
	f->setVerticalSpacing(10);
	f->addRow(tr("&Position"), m_where);
	f->addRow(QString(), m_shown);
	f->addRow(tr("&Comment"), m_comment);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
	m_ok = buttons->addButton(tr("Put in outbox"), QDialogButtonBox::AcceptRole);
	m_ok->setProperty("kind", "primary");
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(22, 18, 22, 18);
	all->setSpacing(14);
	all->addLayout(f);
	all->addWidget(caption(tr("Winlink publishes your position, callsign and comment on a public map.")));
	all->addWidget(buttons);
	connect(m_where, &QLineEdit::textChanged, this, &PositionDialog::read);
	read();
}

void PositionDialog::read()
{
	const bool ok = parsePlace(m_where->text(), &m_place.lat, &m_place.lon);
	m_ok->setEnabled(ok);
	m_shown->setText(ok ? degrees(m_place.lat, 'N', 'S') + ", " + degrees(m_place.lon, 'E', 'W')
			    : tr("Enter a grid square, or latitude and longitude such as 47.61, -122.33."));
}
