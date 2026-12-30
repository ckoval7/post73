/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "requestdialog.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonObject>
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

QLabel *caption(const QString &text)
{
	auto *l = new QLabel(text);
	l->setProperty("role", "caption");
	l->setWordWrap(true);
	return l;
}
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
	f->addRow(caption(tr("Saildocs sends the forecast as a GRIB file. When it arrives, open the message and click "
			     "Show the weather map. "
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
	setMinimumWidth(560);
	const QJsonObject last = Files::read(Files::path("position.json")).object();
	m_useGrid = new QRadioButton(tr("&Grid square"));
	m_useExact = new QRadioButton(tr("&Latitude and longitude"));
	m_grid = new QLineEdit(s.locator);
	m_grid->setAccessibleName(tr("Grid square"));
	m_lat = new QLineEdit(last["lat"].toString());
	m_lat->setPlaceholderText(tr("Such as 47.61"));
	m_lat->setAccessibleName(tr("Latitude"));
	m_lon = new QLineEdit(last["lon"].toString());
	m_lon->setPlaceholderText(tr("Such as -122.33"));
	m_lon->setAccessibleName(tr("Longitude"));
	const QString how = tr("You can type 47.61, 47 36.6 N or 47 36 36 N. South and west are negative, "
			       "or end in S or W. You can also paste both numbers at once.");
	m_lat->setToolTip(how);
	m_lon->setToolTip(how);
	(last["exact"].toBool() ? m_useExact : m_useGrid)->setChecked(true);
	m_comment = new QLineEdit;
	m_comment->setMaxLength(80);
	m_comment->setPlaceholderText(tr("Optional"));
	auto *comment = new QLabel(tr("&Comment"));
	comment->setBuddy(m_comment);
	m_shown = caption({});
	m_shown->setAlignment(Qt::AlignLeft | Qt::AlignTop);
	m_shown->ensurePolished();
	/* Room for both lines, so nothing is cut off when it changes. */
	m_shown->setMinimumHeight(2 * m_shown->fontMetrics().lineSpacing() + 2);
	auto *f = new QGridLayout;
	f->setHorizontalSpacing(14);
	f->setVerticalSpacing(10);
	f->addWidget(m_useGrid, 0, 0);
	f->addWidget(m_grid, 0, 1, 1, 2);
	f->addWidget(m_useExact, 1, 0);
	f->addWidget(m_lat, 1, 1);
	f->addWidget(m_lon, 1, 2);
	f->addWidget(m_shown, 2, 1, 1, 2);
	f->addWidget(comment, 3, 0);
	f->addWidget(m_comment, 3, 1, 1, 2);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
	m_ok = buttons->addButton(tr("Put in outbox"), QDialogButtonBox::AcceptRole);
	m_ok->setProperty("kind", "primary");
	connect(buttons, &QDialogButtonBox::accepted, this, [this] {
		Files::write(Files::path("position.json"), QJsonDocument(QJsonObject {
			{"exact", m_useExact->isChecked()}, {"lat", m_lat->text()}, {"lon", m_lon->text()}}));
		accept();
	});
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(22, 18, 22, 18);
	all->setSpacing(14);
	all->addLayout(f);
	all->addWidget(caption(tr("Winlink publishes your position, callsign and comment on a public map. "
				"If you don't want to be too exact, use your grid square or fewer decimals. "
				"With two decimals, such as 47.61, the map shows you to within about %1.")
				     .arg(s.distance(1))));
	all->addWidget(buttons);
	connect(m_useExact, &QRadioButton::toggled, this, &PositionDialog::read);
	connect(m_grid, &QLineEdit::textEdited, this, [this] { m_useGrid->setChecked(true); read(); });
	for (QLineEdit *e : {m_lat, m_lon})
		connect(e, &QLineEdit::textEdited, this, [this](const QString &text) {
			m_useExact->setChecked(true);
			/* Both at once, as maps copy them. Someone typing goes on in the second. */
			double lat, lon;
			if (text.count(',') == 1 && parsePlace(text, &lat, &lon)) {
				m_lat->setText(text.section(',', 0, 0).trimmed());
				m_lon->setText(text.section(',', 1).trimmed());
				m_lon->setFocus();
				m_lon->end(false);
			}
			read();
		});
	(m_useExact->isChecked() ? m_lat : m_grid)->setFocus();
	read();
}

void PositionDialog::read()
{
	const bool exact = m_useExact->isChecked();
	double lat = 0, lon = 0;
	const bool ok = exact ? parseCoordinate(m_lat->text(), true, &lat) && parseCoordinate(m_lon->text(), false, &lon)
			      : parsePlace(m_grid->text(), &lat, &lon) && !m_grid->text().contains(',')
					&& m_grid->text().trimmed().at(0).isLetter();
	m_place = {reportable(lat), reportable(lon)};
	m_ok->setEnabled(ok);
	if (!ok) {
		m_shown->setText(exact ? tr("Enter your latitude and longitude, such as 47.61 and -122.33.")
				       : tr("Enter a grid square, such as CN87uo."));
		return;
	}
	const QString place = coordinateText(m_place.lat, true) + ", " + coordinateText(m_place.lon, false);
	m_shown->setText(tr("Post73 will send %1.").arg(place)
			 + (exact ? QString() : ' ' + tr("That's the middle of %1.").arg(m_grid->text().trimmed())));
}

DeletePositionDialog::DeletePositionDialog(const QList<PositionReport> &reports, QWidget *parent)
	: QDialog(parent), m_reports(reports)
{
	setWindowTitle(tr("Delete a position report"));
	resize(720, 420);
	m_table = new QTableWidget(int(reports.size()), 4);
	m_table->setHorizontalHeaderLabels({tr("Time (UTC)"), tr("Position"), tr("Comment"), tr("Status")});
	m_table->setAccessibleName(tr("Position reports"));
	QHeaderView *h = m_table->horizontalHeader();
	h->setSectionResizeMode(QHeaderView::ResizeToContents);
	h->setSectionResizeMode(2, QHeaderView::Stretch);
	h->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	m_table->verticalHeader()->hide();
	m_table->verticalHeader()->setDefaultSectionSize(34);
	m_table->setShowGrid(false);
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_table->setSelectionMode(QAbstractItemView::SingleSelection);
	m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	const QString states[] = {tr("In the outbox"), tr("Sent"), tr("Deletion in the outbox"), tr("Deletion sent")};
	for (int r = 0; r < reports.size(); r++) {
		const PositionReport &p = reports[r];
		const QString cells[] = {p.when.toString("yyyy-MM-dd HH:mm"),
					 coordinateText(p.lat, true) + ", " + coordinateText(p.lon, false),
					 p.comment, states[p.state]};
		for (int c = 0; c < 4; c++)
			m_table->setItem(r, c, new QTableWidgetItem(cells[c]));
	}
	m_about = caption({});
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
	m_ok = buttons->addButton(tr("Delete report"), QDialogButtonBox::AcceptRole);
	m_ok->setProperty("kind", "primary");
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(20, 16, 20, 16);
	all->setSpacing(12);
	all->addWidget(m_table, 1);
	all->addWidget(m_about);
	all->addWidget(buttons);
	connect(m_table, &QTableWidget::itemSelectionChanged, this, &DeletePositionDialog::explain);
	explain();
}

PositionReport DeletePositionDialog::chosen() const
{
	const int row = m_table->currentRow();
	return row >= 0 && !m_table->selectedItems().isEmpty() ? m_reports[row] : PositionReport();
}

void DeletePositionDialog::explain()
{
	const PositionReport p = chosen();
	const bool any = !p.mid.isEmpty();
	m_ok->setEnabled(any && p.state != PositionReport::DeleteWaiting);
	if (m_reports.isEmpty())
		m_about->setText(tr("Post73 didn't find any position reports in your mail. It can only delete a report "
				    "if you still have the message you sent."));
	else if (!any)
		m_about->setText(tr("Choose the report you want to delete."));
	else if (p.state == PositionReport::Waiting)
		m_about->setText(tr("Post73 hasn't sent this report yet, so it will just take it out of the outbox."));
	else if (p.state == PositionReport::DeleteWaiting)
		m_about->setText(tr("Post73 will ask Winlink to delete this report the next time you connect."));
	else if (p.state == PositionReport::DeleteSent)
		m_about->setText(tr("You've already asked Winlink to delete this report. If it's still on Winlink's map, "
				    "you can ask again."));
	else
		m_about->setText(tr("Post73 will put a request in the outbox, and Winlink gets it the next time you connect. "
				    "It's the same report with the comment DELETE."));
}
