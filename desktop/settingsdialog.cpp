#include "settingsdialog.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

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
}

SettingsDialog::SettingsDialog(const Settings &s, bool hasPassword, bool firstRun, QWidget *parent)
	: QDialog(parent), m_base(s)
{
	setWindowTitle(firstRun ? tr("Set up your station") : tr("Settings"));
	setMinimumWidth(520);

	m_call = new QLineEdit(s.callsign);
	m_locator = new QLineEdit(s.locator);
	m_locator->setPlaceholderText(tr("For example FN20ab"));
	m_password = new QLineEdit;
	m_password->setEchoMode(QLineEdit::Password);
	m_password->setPlaceholderText(hasPassword ? tr("Saved. Type here to change it.") : QString());
	m_host = new QLineEdit(s.tciHost);
	m_port = new QSpinBox;
	m_port->setRange(1, 65535);
	m_port->setValue(s.tciPort);
	m_port->setButtonSymbols(QAbstractSpinBox::NoButtons);
	m_drive = new QSpinBox;
	m_drive->setRange(1, 100);
	m_drive->setSuffix(" %");
	m_drive->setButtonSymbols(QAbstractSpinBox::NoButtons);
	m_drive->setValue(s.drive);
	m_units = new QComboBox;
	m_units->addItems({tr("Miles"), tr("Kilometers")});
	m_units->setCurrentIndex(s.miles ? 0 : 1);
	m_record = new QCheckBox(tr("Record received audio for troubleshooting"));
	m_record->setToolTip(tr("About 85 MB an hour, in the recordings folder."));
	m_record->setChecked(s.record);

	auto *address = new QHBoxLayout;
	address->addWidget(m_host, 3);
	address->addWidget(m_port, 1);
	auto *addressLabel = new QLabel(tr("&Address and port"));
	addressLabel->setBuddy(m_host);

	/* One form for everything, so that the fields line up. */
	auto *form = new QFormLayout;
	form->setHorizontalSpacing(16);
	form->setVerticalSpacing(8);
	form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	form->addRow(heading(tr("You")));
	form->addRow(tr("&Callsign"), m_call);
	form->addRow(tr("&Grid square"), m_locator);
	form->addRow(tr("Winlink &password"), m_password);
	form->addRow(heading(tr("Radio")));
	form->addRow(tr("Radio"), new QLabel(tr("Thetis over TCI")));
	form->addRow(addressLabel, address);
	form->addRow(tr("&Transmit audio"), m_drive);
	form->addRow(hint(tr("In Thetis, turn on Setup > Serial/Network/Midi CAT > Network > TCI "
			     "Server Running. Also turn on the MOX time-out under Setup > General > "
			     "Options > Options-2, in case this computer crashes while transmitting.")));
	form->addRow(heading(tr("Other")));
	form->addRow(tr("&Distances in"), m_units);
	form->addRow(m_record);

	auto *ok = new QPushButton(firstRun ? tr("Start") : tr("Save"));
	ok->setProperty("kind", "primary");
	ok->setDefault(true);
	auto *cancel = new QPushButton(tr("Cancel"));
	auto *buttons = new QHBoxLayout;
	buttons->addStretch();
	buttons->addWidget(cancel);
	buttons->addWidget(ok);

	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(22, 16, 22, 18);
	all->setSpacing(10);
	all->addLayout(form);
	all->addSpacing(6);
	all->addLayout(buttons);

	connect(ok, &QPushButton::clicked, this, &SettingsDialog::check);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
}

Settings SettingsDialog::settings() const
{
	Settings s = m_base;
	s.callsign = m_call->text().trimmed().toUpper();
	s.locator = m_locator->text().trimmed();
	s.tciHost = m_host->text().trimmed();
	s.tciPort = m_port->value();
	s.drive = m_drive->value();
	s.miles = m_units->currentIndex() == 0;
	s.record = m_record->isChecked();
	return s;
}

void SettingsDialog::check()
{
	const Settings s = settings();
	QString wrong;
	QWidget *where = nullptr;
	if (!Settings::validCallsign(s.callsign)) {
		wrong = tr("Enter your callsign, for example N0CALL.");
		where = m_call;
	} else if (!Settings::validLocator(s.locator)) {
		wrong = tr("Enter a grid square of four or six characters, for example FN20 or FN20ab.");
		where = m_locator;
	} else if (s.tciHost.isEmpty() || s.tciHost.contains(' ')) {
		wrong = tr("Enter the address of the computer running Thetis. "
			   "It is 127.0.0.1 if that is this computer.");
		where = m_host;
	}
	if (where) {
		QMessageBox::information(this, windowTitle(), wrong);
		where->setFocus();
		return;
	}
	accept();
}
