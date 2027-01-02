/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "settingsdialog.h"
#include "devices.h"
#include "gateways.h"
#include "station.h"
#include "uppercase.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QTabBar>
#include <QVBoxLayout>
#include <cmath>
#include <functional>

namespace {
QLabel *heading(const QString &t)
{
	auto *l = new QLabel(t);
	l->setStyleSheet("font-weight: 600; font-size: 15px; margin-top: 6px; margin-left: -3px");
	return l;
}

QLabel *hint(const QString &t)
{
	auto *l = new QLabel(t);
	l->setProperty("role", "caption");
	l->setWordWrap(true);
	return l;
}

/* Fills a list and picks what was chosen before, even if it is unplugged now. */
void fill(QComboBox *box, const QList<Devices::Item> &items, const QString &chosen, const QString &name)
{
	QString keep = box->currentData().toString().isEmpty() ? chosen : box->currentData().toString();
	/* The only one there is, or the only one a radio would be. */
	const auto likely = [&](const QString &part) {
		QString id;
		for (const Devices::Item &i : items)
			if (i.name.contains(part, Qt::CaseInsensitive)) {
				if (!id.isEmpty())
					return QString();
				id = i.id;
			}
		return id;
	};
	if (keep.isEmpty())
		keep = items.size() == 1 ? items.first().id : likely("USB Audio");
	const QString keepName = keep == chosen ? name : box->currentText();
	box->clear();
	if (items.isEmpty() && keep.isEmpty())
		box->addItem(SettingsDialog::tr("None found"));
	else if (keep.isEmpty())
		box->addItem(SettingsDialog::tr("Choose one"));
	for (const Devices::Item &i : items)
		box->addItem(i.name, i.id);
	if (keep.isEmpty())
		return;
	if (box->findData(keep) < 0)
		box->addItem(SettingsDialog::tr("%1 (not plugged in)").arg(keepName), keep);
	box->setCurrentIndex(box->findData(keep));
}

/* Looks again each time it is opened: a radio is often plugged in or switched on
 * while the window is open. */
class PortBox : public QComboBox {
public:
	std::function<void()> refresh;
	void showPopup() override
	{
		refresh();
		QComboBox::showPopup();
	}
};
}

SettingsDialog::SettingsDialog(const Settings &s, bool hasPassword, bool guided, QWidget *parent)
	: QDialog(parent), m_base(s)
{
	setWindowTitle(guided ? tr("Set up your station") : tr("Settings"));
	setMinimumWidth(520);

	m_call = new QLineEdit(s.callsign);
	m_call->setValidator(new Uppercase(m_call));
	m_locator = new QLineEdit(s.locator);
	m_locator->setPlaceholderText(tr("For example FN20ab"));
	m_password = new QLineEdit;
	m_password->setEchoMode(QLineEdit::Password);
	m_password->setPlaceholderText(hasPassword ? tr("Saved. Type here to change it.") : QString());
	const bool flrig = s.radio == Settings::Radio::Flrig;
	m_host = new QLineEdit(flrig ? s.flrigHost : s.tciHost);
	m_port = new QSpinBox;
	m_port->setRange(1, 65535);
	m_port->setValue(flrig ? s.flrigPort : s.tciPort);
	m_port->setButtonSymbols(QAbstractSpinBox::NoButtons);

	m_radio = new QComboBox;             /* In the order of Settings::Radio. */
	m_radio->addItems({tr("Thetis (TCI)"), tr("Icom (IC-7300 and others with CI-V)"), tr("Kenwood (CAT)"),
			   tr("Yaesu (CAT)"), tr("Any other radio, through flrig")});
	m_radio->setCurrentIndex(int(s.radio));
	auto *serial = new PortBox;
	serial->refresh = [this] { fillPorts(); };
	m_serial = serial;
	m_serial->setEditable(true);         /* For a port that no list has. */
	m_serial->setInsertPolicy(QComboBox::NoInsert);
	m_serial->setToolTip(tr("Choose a port, or type its name"));
	m_baud = new QComboBox;
	for (int b : {4800, 9600, 19200, 38400, 57600, 115200})
		m_baud->addItem(QString::number(b), b);
	m_baud->setCurrentIndex(qMax(0, m_baud->findData(s.baud)));
	m_in = new QComboBox;
	m_out = new QComboBox;
	for (QComboBox *b : {m_serial, m_in, m_out}) {
		/* Sound device names can be very long. */
		b->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
		b->setMinimumContentsLength(20);
	}
	fillPorts();
	for (QComboBox *b : {m_in, m_out})
		b->addItem(tr("Looking\u2026"));

	m_drive = new QSpinBox;
	m_drive->setRange(1, 100);
	m_drive->setSuffix(" %");
	m_drive->setButtonSymbols(QAbstractSpinBox::NoButtons);
	m_drive->setValue(s.drive);
	m_modem = new QComboBox;             /* In the order of Settings::Modem. */
	m_modem->addItems({tr("ARDOP"), tr("Mercury"), tr("Data2G"), tr("VARA HF (untested, not supported)")});
	m_modem->setCurrentIndex(int(s.modem));
	m_mercury = new QComboBox;
	m_mercury->addItems({tr("Let Post73 start it"), tr("Already running")});
	m_mercury->setCurrentIndex(s.runMercury ? 0 : 1);
	m_modemHost = new QLineEdit(s.modemHost);
	m_modemPort = new QSpinBox;
	m_modemPort->setRange(1, 65534);
	m_modemPort->setValue(s.modemPort);
	m_modemPort->setButtonSymbols(QAbstractSpinBox::NoButtons);
	m_modemAddress = new QWidget;
	auto *modemAddress = new QHBoxLayout(m_modemAddress);
	modemAddress->setContentsMargins(0, 0, 0, 0);
	modemAddress->addWidget(m_modemHost, 3);
	modemAddress->addWidget(m_modemPort, 1);
	m_modemAddress->setMinimumHeight(m_modemHost->sizeHint().height());
	m_units = new QComboBox;
	m_units->addItems({tr("Miles"), tr("Kilometers")});
	m_units->setCurrentIndex(s.miles ? 0 : 1);
	m_record = new QCheckBox(tr("Record received audio for troubleshooting"));
	m_record->setToolTip(tr("About 85 MB an hour, in the recordings folder."));
	m_record->setChecked(s.record);
	m_debugLog = new QCheckBox(tr("Write a debug log for troubleshooting"));
	m_debugLog->setToolTip(tr("Adds details to modem.log, such as which receiver read each frame."));
	m_debugLog->setChecked(s.debugLog);

	m_address = new QWidget;
	auto *address = new QHBoxLayout(m_address);
	address->setContentsMargins(0, 0, 0, 0);
	address->addWidget(m_host, 3);
	address->addWidget(m_port, 1);
	auto *addressLabel = new QLabel(tr("&Address and port"));
	addressLabel->setBuddy(m_host);

	/* One form for everything, so that the fields line up. */
	auto *form = new FormLayout;
	m_form = form;
	form->setHorizontalSpacing(16);
	form->setVerticalSpacing(8);
	form->addRow(heading(tr("You")));
	form->addRow(tr("&Callsign"), m_call);
	form->addRow(tr("&Grid square"), m_locator);
	form->addRow(tr("Winlink &password"), m_password);
	const int radioRow = form->rows();
	form->addRow(heading(tr("Radio")));
	form->addRow(tr("&Radio"), m_radio);
	form->addRow(addressLabel, m_address);
	form->addRow(tr("CAT po&rt"), m_serial);
	form->addRow(tr("CAT &speed"), m_baud);
	form->addRow(tr("Sound from the radio"), m_in);
	form->addRow(tr("Sound to the radio"), m_out);
	form->addRow(tr("&Transmit audio"), m_drive);
	m_hint = hint(QString());
	m_hint->setMinimumHeight(56);
	m_hint->setAlignment(Qt::AlignLeft | Qt::AlignTop);
	m_address->setMinimumHeight(m_host->sizeHint().height());
	form->addRow(m_hint);
	const int otherRow = form->rows();
	form->addRow(heading(tr("Modem")));
	form->addRow(tr("&Modem"), m_modem);
	form->addRow(tr("Mercury"), m_mercury);
	form->addRow(tr("Modem's address and port"), m_modemAddress);
	m_modemHint = hint(QString());
	m_modemHint->setMinimumHeight(72);
	m_modemHint->setAlignment(Qt::AlignLeft | Qt::AlignTop);
	m_modemHint->setOpenExternalLinks(true);
	form->addRow(m_modemHint);
	form->addRow(heading(tr("Other")));
	form->addRow(tr("&Distances in"), m_units);
	form->addRow(m_record);
	form->addRow(m_debugLog);
	for (int i = 0; i < radioRow; i++)
		m_youRows << i;
	for (int i = radioRow; i < otherRow; i++)
		m_radioRows << i;
	for (int i = otherRow; i < form->rows(); i++)
		m_otherRows << i;

	m_checkPage = new QWidget;
	auto *checks = new FormLayout(m_checkPage);
	checks->setContentsMargins(0, 0, 0, 0);
	checks->setHorizontalSpacing(16);
	checks->setVerticalSpacing(12);
	checks->addRow(heading(tr("Check the radio")));
	m_stateText = new QLabel;
	m_stateText->setWordWrap(true);
	m_freqText = new QLabel;
	m_levelText = new QLabel;
	m_checkHint = hint(QString());
	m_checkHint->setMinimumHeight(56);           /* Its text changes, the window should not. */
	m_checkHint->setAlignment(Qt::AlignLeft | Qt::AlignTop);
	checks->addRow(tr("Radio"), m_stateText);
	checks->addRow(tr("Dial frequency"), m_freqText);
	checks->addRow(tr("Receive level"), m_levelText);
	checks->addRow(m_checkHint);

	m_ok = new QPushButton(tr("Save"));
	m_ok->setProperty("kind", "primary");
	m_ok->setDefault(true);
	m_back = new QPushButton(tr("Back"));
	m_cancel = new QPushButton(tr("Cancel"));
	auto *buttons = new QHBoxLayout;
	buttons->addWidget(m_back);
	buttons->addStretch();
	buttons->addWidget(m_cancel);
	buttons->addWidget(m_ok);

	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(22, 16, 22, 18);
	all->setSpacing(10);
	m_tabs = new QTabWidget;
	auto *station = new QWidget;
	auto *stationLayout = new QVBoxLayout(station);
	stationLayout->addLayout(form);
	stationLayout->addStretch();
	m_tabs->addTab(station, tr("Station"));
	QWidget *calling = callingPage();
	if (guided) {                        /* Not asked here. As a tab, it would add its height to every step. */
		calling->setParent(this);
		calling->hide();
	} else {
		m_tabs->addTab(calling, tr("Calling"));
	}
	m_tabs->setDocumentMode(true);
	all->addWidget(m_tabs);
	all->addWidget(m_checkPage);
	all->addStretch();
	all->addSpacing(6);
	all->addLayout(buttons);

	connect(m_radio, &QComboBox::currentIndexChanged, this, &SettingsDialog::radioChanged);
	connect(m_modem, &QComboBox::currentIndexChanged, this, &SettingsDialog::showRadio);
	connect(m_mercury, &QComboBox::currentIndexChanged, this, &SettingsDialog::showRadio);
	connect(&m_list, &QProcess::finished, this, [this] {
		const Devices::Audio a = Devices::parseAudio(QString::fromUtf8(m_list.readAllStandardOutput()));
		fill(m_in, a.inputs, m_base.audioIn, m_base.audioInName);
		fill(m_out, a.outputs, m_base.audioOut, m_base.audioOutName);
	});
	connect(m_ok, &QPushButton::clicked, this, &SettingsDialog::next);
	connect(m_back, &QPushButton::clicked, this, [this] { showStep(Step(m_step - 1)); });
	connect(m_cancel, &QPushButton::clicked, this, &QDialog::reject);
	if (guided)
		m_guidedHeight = tallestRadio();
	showStep(guided ? You : Everything);
}

void SettingsDialog::radioChanged()
{
	/* flrig and Thetis each have an address; do not carry one to the other. */
	m_host->setText(radio() == Settings::Radio::Flrig ? m_base.flrigHost : m_base.tciHost);
	m_port->setValue(radio() == Settings::Radio::Flrig ? m_base.flrigPort : m_base.tciPort);
	if (radio() != m_base.radio) {       /* The usual speed for each make. */
		int usual = 9600;
		if (radio() == Settings::Radio::Icom)
			usual = 115200;
		else if (radio() == Settings::Radio::Yaesu)
			usual = 38400;
		m_baud->setCurrentIndex(m_baud->findData(usual));
	} else {
		m_baud->setCurrentIndex(qMax(0, m_baud->findData(m_base.baud)));
	}
	showRadio();
}

QWidget *SettingsDialog::callingPage()
{
	const Settings &s = m_base;
	m_tryNext = new QCheckBox(tr("If a gateway doesn't answer or the link fails, call the &next one"));
	m_tryNext->setChecked(s.tryNext);
	m_anyBand = new QComboBox;
	m_anyBand->addItems({tr("Stay on the same band"), tr("Step through bands")});
	m_anyBand->setCurrentIndex(s.anyBand ? 1 : 0);
	m_bandBox = new QWidget;
	auto *bands = new QGridLayout(m_bandBox);
	bands->setContentsMargins(0, 0, 0, 0);
	int n = 0;
	for (const char *b : {"160", "80", "60", "40", "30", "20", "17", "15", "12", "10"}) {
		auto *c = new QCheckBox(b);
		c->setChecked(s.tryBands.contains(b));
		bands->addWidget(c, n / 5, n % 5);
		m_bands << c;
		n++;
	}
	m_tryFar = new QSpinBox;
	m_tryFar->setRange(0, 20000);
	m_tryFar->setSingleStep(100);
	m_tryFar->setSpecialValueText(tr("Any distance"));
	m_tryFar->setButtonSymbols(QAbstractSpinBox::NoButtons);
	const auto showFar = [this](bool miles, double km) {
		m_tryFar->setSuffix(miles ? tr(" miles") : tr(" km"));
		m_tryFar->setValue(qRound(miles ? km / 1.609344 : km));
	};
	showFar(s.miles, s.tryKm);
	connect(m_units, &QComboBox::currentIndexChanged, this, [this, showFar](int i) {
		showFar(i == 0, m_tryFar->value() * (i == 0 ? 1 : 1.609344));
	});
	m_tryCalls = new QSpinBox;
	m_tryCalls->setRange(1, 15);
	m_tryCalls->setValue(s.tryCalls);
	m_tryCalls->setButtonSymbols(QAbstractSpinBox::NoButtons);

	auto *page = new QWidget;
	auto *f = new FormLayout(page);
	f->setHorizontalSpacing(16);
	f->setVerticalSpacing(10);
	f->addRow(m_tryNext);
	f->addRow(tr("&Bands"), m_anyBand);
	f->addRow(tr("Meters"), m_bandBox);
	f->addRow(tr("&Gateway distance limit"), m_tryFar);
	f->addRow(tr("&Calls per gateway"), m_tryCalls);
	auto *about = hint(tr("Post73 tries your favorites first, then ranks other gateways by "
			      "distance, time of day and past replies. It skips gateways off the air "
			      "at this hour and channels that stay busy. It stops when a session "
			      "goes through, it runs out of gateways or you choose Stop calling."));
	about->setMinimumHeight(76);
	f->addRow(about);
	auto *antenna = hint(tr("The radio retunes and transmits automatically on each band you "
				"select. Pick only bands your antenna and amplifier can handle."));
	antenna->setMinimumHeight(40);
	f->addRow(antenna);

	const auto show = [this, f, antenna] {
		const bool on = m_tryNext->isChecked(), all = m_anyBand->currentIndex() == 1;
		for (QWidget *w : {static_cast<QWidget *>(m_anyBand), static_cast<QWidget *>(m_tryFar),
				   static_cast<QWidget *>(m_tryCalls), m_bandBox})
			w->setEnabled(on);
		f->setRowVisible(m_bandBox, all);
		f->setRowVisible(antenna, all);
	};
	connect(m_tryNext, &QCheckBox::toggled, this, show);
	connect(m_anyBand, &QComboBox::currentIndexChanged, this, show);
	show();
	return page;
}

void SettingsDialog::showRows(Step step)
{
	m_step = step;
	for (int i : m_youRows)
		m_form->setRowVisible(i, step == Everything || step == You);
	for (int i : m_radioRows)
		m_form->setRowVisible(i, step == Everything || step == Radio);
	for (int i : m_otherRows)
		m_form->setRowVisible(i, step == Everything);
	m_tabs->tabBar()->setVisible(step == Everything);
	m_tabs->setVisible(step != Check);
	m_checkPage->setVisible(step == Check);
}

void SettingsDialog::showStep(Step step)
{
	showRows(step);
	m_back->setVisible(step == Radio || step == Check);
	m_cancel->setVisible(step != Check);
	if (step == Everything)
		m_ok->setText(tr("Save"));
	else
		m_ok->setText(step == Check ? tr("Finish") : tr("Next"));
	if (step != Everything)
		setWindowTitle(tr("Set up your station, step %1 of 3").arg(int(step)));
	if (step == Everything || step == Radio)
		showRadio();
	if (step == Check) {
		showModem(false, QString());
		emit tryRadio();
	}
	if (step == Radio)
		m_radio->setFocus();
	else if (step == Check)
		m_ok->setFocus();
	else
		m_call->setFocus();
	fit();
}

/* Qt remembers how tall the rows were and only looks again once the window is up
 * and idle. Asked before that, it makes room for the rows just hidden too. */
void SettingsDialog::fit()
{
	m_form->invalidate();
	for (QWidget *w = m_form->parentWidget(); w != this; w = w->parentWidget()) {
		if (w->layout())
			w->layout()->invalidate();
		w->updateGeometry();
	}
	layout()->invalidate();
	if (m_step == Everything) {
		adjustSize();
		return;
	}
	/* The guided setup keeps one height, so that its buttons stay put. */
	setMinimumHeight(qMax(m_guidedHeight, layout()->totalMinimumSize().height()));
	if (!isVisible())
		resize(minimumSize());
}

/* The radio step is the tallest of the guided setup, and how tall depends on the radio. */
int SettingsDialog::tallestRadio()
{
	const QSignalBlocker quiet(m_radio);
	const int chosen = m_radio->currentIndex();
	int tallest = 0;
	showRows(Radio);
	for (int i = 0; i < m_radio->count(); i++) {
		m_radio->setCurrentIndex(i);
		showRadioRows();
		fit();
		tallest = qMax(tallest, minimumHeight());
	}
	m_radio->setCurrentIndex(chosen);
	return tallest;
}

void SettingsDialog::next()
{
	if (!check())
		return;
	if (m_step == You || m_step == Radio)
		showStep(Step(m_step + 1));
	else
		accept();
}

void SettingsDialog::showModem(bool up, const QString &problem)
{
	m_up = up;
	if (up) {
		m_stateText->setText(tr("Connected"));
		m_checkHint->setText(
			tr("Turn the dial and check that the frequency here follows. Adjust the receive level "
			   "until it's good. If it's too loud, turn down your radio's audio output first, "
			   "then your computer's input. Post73 won't transmit."));
		return;
	}
	m_stateText->setText(problem.isEmpty() ? tr("Connecting\u2026") : problem);
	showFrequency(0);
	showLevel(QString());
	m_checkHint->setText(problem.isEmpty() ? QString()
		: tr("Post73 will keep trying. Go back to change your radio "
		     "settings or finish and use File > Settings later."));
}

void SettingsDialog::showFrequency(quint64 hz) { m_freqText->setText(hz ? frequencyText(hz) : tr("Not known yet")); }
void SettingsDialog::showLevel(const QString &words)
{
	if (modem() != Settings::Modem::Ardop)
		m_levelText->setText(tr("Not shown with %1").arg(settings().modemName()));
	else
		m_levelText->setText(words.isEmpty() ? tr("Nothing heard yet") : words);
}

void SettingsDialog::showModemChoice()
{
	const bool all = m_step == Everything, ardop = modem() == Settings::Modem::Ardop;
	m_form->setRowVisible(m_mercury, all && modem() == Settings::Modem::Mercury);
	m_form->setRowVisible(m_modemAddress, all && !ardop && !runsMercury());
	m_form->setRowVisible(m_modemHint, all && !ardop);
	m_form->setRowVisible(m_drive, ardop && (all || m_step == Radio));
	m_form->setRowVisible(m_record, all && ardop);
	m_form->setRowVisible(m_debugLog, all && ardop);
	const QString common = radio() == Settings::Radio::Thetis
		? tr(" Turn on VAC 1 in Thetis. This modem doesn't use TCI for audio.") : QString();
	if (runsMercury())
		m_modemHint->setText((Station::mercury().isEmpty()
			? tr("Mercury isn't installed. "
			     "<a href='https://github.com/Rhizomatica/mercury/releases'>Download Mercury</a>.")
			: tr("Mercury uses the devices above. You can only call stations that also use Mercury."))
			+ common);
	else if (modem() == Settings::Modem::Mercury)
		m_modemHint->setText(tr("In Mercury, select the radio's sound devices. "
					"Set PTT to None. Post73 keys the radio.") + common);
	else if (modem() == Settings::Modem::Data2G)
		m_modemHint->setText(tr("Start <a href='https://github.com/arodland/Data2G/releases'>Data2G</a> "
					"yourself and select the radio's sound devices. Set its Radio and "
					"Keyed by to None, because Post73 keys the radio. You can only call "
					"other Data2G stations.")
			/* Data2G can use TCI itself, but then both programs would key Thetis. */
			+ (radio() == Settings::Radio::Thetis
				? tr(" For its audio, turn on VAC 1 in Thetis instead of using TCI.") : QString()));
	else if (!ardop)
		m_modemHint->setText(tr("VARA HF is untested. Start it yourself and select the radio's "
					"sound devices. Leave PTT off because Post73 keys the radio.") + common);
}

void SettingsDialog::showRadio()
{
	showRadioRows();
	if (m_form->isRowVisible(m_in))
		findDevices();
	fit();
}

void SettingsDialog::showRadioRows()
{
	showModemChoice();
	const bool sound = modem() == Settings::Modem::Ardop ? radio() != Settings::Radio::Thetis : runsMercury();
	const bool flrig = radio() == Settings::Radio::Flrig, thetis = radio() == Settings::Radio::Thetis;
	m_form->setRowVisible(m_address, thetis || flrig);
	m_form->setRowVisible(m_serial, !thetis && !flrig);
	m_form->setRowVisible(m_baud, !thetis && !flrig);
	m_form->setRowVisible(m_in, sound);
	m_form->setRowVisible(m_out, sound);
	switch (radio()) {
	case Settings::Radio::Thetis:
		m_hint->setText(tr("In Thetis, turn on Setup > Serial/Network/Midi CAT > Network > TCI "
				   "Server Running. Also turn on the MOX time-out under Setup > General > "
				   "Options > Options-2, in case this computer crashes while transmitting."));
		break;
	case Settings::Radio::Icom:
		m_hint->setText(tr("Match CAT speed to the CI-V USB baud rate in the radio's menu. Look for "
				   "USB Audio CODEC, the usual name for the radio's sound devices."));
		break;
	case Settings::Radio::Flrig:
		m_hint->setText(tr("Start flrig first and connect it to your radio. In "
				   "flrig's transceiver setup, choose a PTT method. "
				   "Otherwise the radio won't transmit and Post73 can't tell."));
		break;
	default:
		m_hint->setText(tr("Match CAT speed to the radio's menu setting. Use data mode. The "
				   "radio's sound devices usually appear as USB Audio CODEC."));
	}
}

void SettingsDialog::findDevices()
{
	if (m_list.state() == QProcess::NotRunning && m_in->currentData().isNull())
		m_list.start(Station::program("ardopb"), {"--list-devices"});
}

/* What is chosen or typed stays, whether or not it is there now. */
void SettingsDialog::fillPorts()
{
	const QList<Devices::Item> ports = Devices::serialPorts();
	QString keep = m_serial->count() || !m_serial->currentText().isEmpty() ? serialPort() : m_base.serialPort;
	if (keep.isEmpty() && ports.size() == 1)
		keep = ports.first().id;
	m_serial->clear();
	for (const Devices::Item &i : ports)
		m_serial->addItem(i.name, i.id);
	m_serial->lineEdit()->setPlaceholderText(ports.isEmpty() ? tr("No ports found. Type a name")
								 : tr("Choose one, or type its name"));
	const int at = m_serial->findData(keep, Qt::UserRole, Qt::MatchFixedString);
	m_serial->setCurrentIndex(at);
	if (at < 0)
		m_serial->setEditText(keep);
}

QString SettingsDialog::serialPort() const
{
	const int at = m_serial->findText(m_serial->currentText());
	return at < 0 ? Devices::typedPort(m_serial->currentText()) : m_serial->itemData(at).toString();
}

Settings SettingsDialog::settings() const
{
	Settings s = m_base;
	s.callsign = m_call->text().trimmed().toUpper();
	s.locator = m_locator->text().trimmed();
	s.drive = m_drive->value();
	s.miles = m_units->currentIndex() == 0;
	s.record = m_record->isChecked();
	s.debugLog = m_debugLog->isChecked();
	s.modem = modem();
	s.runMercury = m_mercury->currentIndex() == 0;
	s.modemHost = m_modemHost->text().trimmed();
	s.modemPort = m_modemPort->value();
	s.tryNext = m_tryNext->isChecked();
	s.anyBand = m_anyBand->currentIndex() == 1;
	s.tryBands.clear();
	for (const QCheckBox *b : m_bands)
		if (b->isChecked())
			s.tryBands << b->text();
	s.tryCalls = m_tryCalls->value();
	/* Left as it was unless changed, so that it does not drift by rounding. */
	const double km = m_tryFar->value() * (s.miles ? 1.609344 : 1);
	if (std::abs(km - s.tryKm) > 1)
		s.tryKm = km;
	s.radio = radio();
	if (s.radio == Settings::Radio::Thetis) {
		s.tciHost = m_host->text().trimmed();
		s.tciPort = m_port->value();
	} else if (s.radio == Settings::Radio::Flrig) {
		s.flrigHost = m_host->text().trimmed();
		s.flrigPort = m_port->value();
	} else {
		s.serialPort = serialPort();
		s.baud = m_baud->currentData().toInt();
	}
	/* Kept as they were if the list has not arrived. */
	if (!m_in->currentData().isNull() && m_in->currentData().toString() != s.audioIn) {
		s.audioIn = m_in->currentData().toString();
		s.audioInName = m_in->currentText();
	}
	if (!m_out->currentData().isNull() && m_out->currentData().toString() != s.audioOut) {
		s.audioOut = m_out->currentData().toString();
		s.audioOutName = m_out->currentText();
	}
	return s;
}

QString SettingsDialog::stationProblem(const Settings &s, QWidget **where) const
{
	if (!Settings::validCallsign(s.callsign)) {
		*where = m_call;
		return tr("Enter your callsign, for example N0CALL.");
	}
	if (!Settings::validLocator(s.locator)) {
		*where = m_locator;
		return tr("Enter a grid square of four or six characters, for example FN20 or FN20ab.");
	}
	return {};
}

QString SettingsDialog::radioProblem(const Settings &s, QWidget **where) const
{
	const QString address = tr("Enter the address of the computer running "
				   "%1. If it's this one, use 127.0.0.1.");
	const QString host = m_host->text().trimmed();
	if (m_form->isRowVisible(m_address) && (host.isEmpty() || host.contains(' '))) {
		*where = m_host;
		return address.arg(s.radio == Settings::Radio::Flrig ? "flrig" : "Thetis");
	}
	if (s.usesSerial() && s.serialPort.isEmpty()) {
		*where = m_serial;
		return tr("Choose the CAT port the radio is connected to.");
	}
	if (s.usesSound() && s.audioIn.isEmpty()) {
		*where = m_in;
		return tr("Choose the input device for audio from your radio.");
	}
	if (s.usesSound() && s.audioOut.isEmpty()) {
		*where = m_out;
		return tr("Choose the output device for audio to your radio.");
	}
	if (m_form->isRowVisible(m_modemAddress) && (s.modemHost.isEmpty() || s.modemHost.contains(' '))) {
		*where = m_modemHost;
		return address.arg(s.modemName());
	}
	if (s.startsMercury() && Station::mercury().isEmpty()) {
		*where = m_modem;
		return tr("Mercury isn't installed. Install it or choose ARDOP.");
	}
	return {};
}

bool SettingsDialog::check()
{
	const Settings s = settings();
	QString wrong;
	QWidget *where = nullptr;
	if (m_step == Everything || m_step == You)
		wrong = stationProblem(s, &where);
	if (!where && (m_step == Everything || m_step == Radio))
		wrong = radioProblem(s, &where);
	if (!where && m_step == Everything && s.tryNext && s.anyBand && s.tryBands.isEmpty()) {
		wrong = tr("Choose at least one band to step through.");
		where = m_bandBox;
	}
	if (!where)
		return true;
	m_tabs->setCurrentIndex(where == m_bandBox ? 1 : 0);
	QMessageBox::information(this, windowTitle(), wrong);
	where->setFocus();
	return false;
}
