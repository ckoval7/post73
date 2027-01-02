/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "mainwindow.h"

#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QMenuBar>
#include <QMessageBox>
#include <QSettings>
#include <QSplitter>
#include <QStatusBar>
#include <QToolBar>
#include <QUrl>
#include <QVBoxLayout>
#include <functional>
#include <utility>

#include "about.h"
#include "appversion.h"
#include "composewindow.h"
#include "gatewaydialog.h"
#include "mapwindow.h"
#include "sessionwords.h"
#include "settingsdialog.h"
#include "updates.h"
#include "weatherwindow.h"

extern "C" {
#include "codec/frame.h"
#include "link/quality.h"
}

static QIcon icon(const char *name) { return QIcon(QStringLiteral(":/icons/%1.svg").arg(QLatin1String(name))); }

static QAction *add(QMenu *m, const QString &text, const std::function<void()> &slot, const QKeySequence &key = {})
{
	QAction *a = m->addAction(text);
	a->setShortcut(key);
	QObject::connect(a, &QAction::triggered, m, slot);
	return a;
}

MainWindow::MainWindow() : m_settings(Settings::load())
{
	m_station = new Station(this);
	m_pat = new PatClient(this);
	m_telemetry = new TelemetryClient(this);
	m_session = new Session(m_settings, &m_log, m_station, m_pat, this);
	m_mail = new MailView(m_settings, m_station, m_pat);
	m_forms = new MailForms(m_settings, m_pat, m_mail, this);
	m_mailActions = new MailActions(m_settings, m_pat, m_mail, m_forms, this);
	m_status = new StationStatus(statusBar());
	m_updates = new Updates(m_settings, AppVersion::own().name, this);
	connect(m_updates, &Updates::logged, m_station, &Station::note);

	m_map = std::make_unique<MapWindow>(m_pat, &m_log);
	m_map->useSettings(m_settings);

	setWindowTitle(AppVersion::own().title());
	resize(1280, 820);
	setMinimumSize(980, 620);
	buildMenus();
	buildToolBar();
	buildCentre();
	connectMail();
	connectSession();
	connectStation();
	connectTelemetry();

	m_applyTimer.setSingleShot(true);
	connect(&m_applyTimer, &QTimer::timeout, this, [this] {
		if (m_session->state().idle())
			applySettings();
		else
			m_applyLater = true;
	});

	m_panel->setModemMenu(m_modemMenu);
	m_panel->setHeadersFirst(m_settings.headersFirst);
	m_panel->setGateways(m_log, m_settings.modemKey());
	setModem(false, tr("Starting the modem"));
	m_mail->showFolder(MailView::Inbox);
	enableMailActions();
	updateSession();

	const QSettings geometry(Files::path("window.ini"), QSettings::IniFormat);
	restoreGeometry(geometry.value("geometry").toByteArray());
	m_split->restoreState(geometry.value("panel").toByteArray());
}

MainWindow::~MainWindow() = default;

void MainWindow::buildMenus()
{
	buildMailMenus();
	buildRadioMenu();

	QMenu *tools = menuBar()->addMenu(tr("&Tools"));
	m_guideAct = add(tools, tr("&Guided setup\u2026"), [this] { editSettings(true); });
	m_book = add(tools, tr("&Address book"), [this] { m_mailActions->openAddressBook(); }, QKeySequence("Ctrl+B"));
	m_book->setIcon(icon("contacts"));
	tools->addSeparator();
	add(tools, tr("&Request weather and bulletins\u2026"), [this] { m_forms->request(); });
	add(tools, tr("Open a &weather file\u2026"), [this] { WeatherWindow::openFile(m_settings, this); });
	add(tools, tr("Send &position report\u2026"), [this] { m_forms->sendPosition(); });
	add(tools, tr("&Delete a position report\u2026"), [this] { m_forms->deletePosition(); });
	add(tools, tr("&Message log (ICS-309)\u2026"), [this] { m_mailActions->messageLog(); });
	tools->addSeparator();
	add(tools, tr("&Live log"), [this] { m_live.open(); }, QKeySequence("Ctrl+L"));
	add(tools, tr("Open the lo&g folder"),
	    [] { QDesktopServices::openUrl(QUrl::fromLocalFile(Files::path(QString()))); });

	QMenu *help = menuBar()->addMenu(tr("&Help"));
	add(help, tr("&Check for updates\u2026"), [this] { m_updates->checkNow(); });
	help->addSeparator();
	add(help, tr("&About Post73"), [this] { showAbout(this); });
}

void MainWindow::buildMailMenus()
{
	QMenu *file = menuBar()->addMenu(tr("&File"));
	m_write = add(file, tr("&New message"), [this] { m_mailActions->compose({}); }, QKeySequence::New);
	m_write->setIcon(icon("new"));
	m_form = add(file, tr("New &form\u2026"), [this] { m_forms->newForm(); }, QKeySequence("Ctrl+Shift+N"));
	m_form->setIcon(icon("form"));
	m_form->setToolTip(tr("Fill in a Winlink form, such as ICS-213 or a check-in"));
	file->addSeparator();
	add(file, tr("New f&older\u2026"), [this] { m_mailActions->newFolder(); });
	file->addSeparator();
	m_saveAct = add(file, tr("Save message &as\u2026"), [this] { m_mailActions->saveMessage(); }, QKeySequence::Save);
#ifdef HAVE_PRINTING
	m_printAct = add(file, tr("&Print\u2026"), [this] { m_mailActions->printMessage(); }, QKeySequence::Print);
#endif
	file->addSeparator();
	m_settingsAct = add(file, tr("&Settings\u2026"), [this] { editSettings(false); }, QKeySequence("Ctrl+,"));
	file->addSeparator();
	add(file, tr("E&xit"), [this] { close(); }, QKeySequence::Quit);

	QMenu *edit = menuBar()->addMenu(tr("&Edit"));
	add(edit, tr("&Copy"), [this] { m_mail->reader()->copy(); }, QKeySequence::Copy);
	add(edit, tr("Select &all"), [this] { m_mail->selectAll(); }, QKeySequence::SelectAll);
	edit->addSeparator();
	add(edit, tr("&Search messages"), [this] { m_search->setFocus(); m_search->selectAll(); }, QKeySequence::Find);

	QMenu *view = menuBar()->addMenu(tr("&View"));
	const QString names[] = {tr("&Inbox"), tr("&Outbox"), tr("&Sent"), tr("&Drafts"), tr("&Archive"), tr("D&eleted")};
	for (int i = 0; i < MailView::Own; i++)
		add(view, names[i], [this, i] { m_mail->showFolder(i); }, QKeySequence(Qt::CTRL | Qt::Key(Qt::Key_1 + i)));
	view->addSeparator();
	add(view, tr("Gateway &map"), [this] { m_map->open(); }, QKeySequence("Ctrl+M"));
	view->addSeparator();
	add(view, tr("&Refresh"), [this] { m_mail->refresh(); }, QKeySequence::Refresh);

	QMenu *message = menuBar()->addMenu(tr("&Message"));
	m_messageMenu = message;
	m_reply = add(message, tr("&Reply"), [this] { m_mailActions->reply(false); }, QKeySequence("Ctrl+R"));
	m_reply->setIcon(icon("reply"));
	m_replyAll = add(message, tr("Reply to &all"), [this] { m_mailActions->reply(true); }, QKeySequence("Ctrl+Shift+R"));
	m_forward = add(message, tr("&Forward"), [this] { m_mailActions->forward(); }, QKeySequence("Ctrl+Shift+F"));
	m_forward->setIcon(icon("forward"));
	m_asNew = add(message, tr("Use as &new message"), [this] { m_mailActions->editAsNew(); });
	m_addSender = add(message, tr("Add &sender to the address book\u2026"), [this] { m_mailActions->addSender(); });
	message->addSeparator();
	m_archive = add(message, tr("Move to Ar&chive"), [this] { m_mailActions->moveSelected("archive"); }, QKeySequence("Ctrl+E"));
	m_moveMenu = message->addMenu(tr("&Move to"));
	connect(m_moveMenu, &QMenu::aboutToShow, this, [this] { m_mailActions->fillMoveMenu(m_moveMenu); });
	m_unread = add(message, tr("Mark as &unread"), [this] { m_mailActions->markUnread(); }, QKeySequence("Ctrl+U"));
	m_delete = add(message, tr("&Delete"), [this] { m_mailActions->removeSelected(); }, QKeySequence::Delete);
	m_delete->setIcon(icon("delete"));
}

void MainWindow::buildRadioMenu()
{
	QMenu *radio = menuBar()->addMenu(tr("&Radio"));
	m_connectAct = add(radio, tr("&Connect"), [this] { connectNow(); }, QKeySequence("F9"));
	m_stopAct = add(radio, tr("&Stop"), [this] { m_session->stop(); }, QKeySequence("Ctrl+."));
	m_skipAct = add(radio, tr("S&kip this gateway"), [this] { m_session->skip(); }, QKeySequence("Ctrl+K"));
	radio->addSeparator();
	m_findAct = add(radio, tr("&Find a gateway\u2026"), [this] { findGateway(); }, QKeySequence("Ctrl+G"));
	m_enterAct = add(radio, tr("&Enter a station\u2026"), [this] { enterGateway(); });

	radio->addSeparator();
	m_modemMenu = radio->addMenu(tr("&Modem"));
	m_modemChoice = new QActionGroup(this);
	m_answerAct = radio->addAction(tr("&Answer calls from other stations"));
	m_answerAct->setCheckable(true);
	connect(m_answerAct, &QAction::toggled, this, [this](bool on) {
		m_session->setAnswering(on);
		reloadPat();              /* Pat reads this from its settings. */
		updateSession();
	});

	radio->addSeparator();
	m_internetAct = add(radio, tr("Get mail over the &internet"), [this] { m_session->startInternet(); }, QKeySequence("Shift+F9"));
	m_internetAct->setIcon(icon("internet"));
	m_internetAct->setIconText(tr("Internet mail"));
	m_internetAct->setToolTip(tr("Send and receive over the internet, without the radio"));
}

void MainWindow::buildToolBar()
{
	auto *bar = new QToolBar(tr("Toolbar"));
	bar->setMovable(false);
	bar->setContextMenuPolicy(Qt::PreventContextMenu);
	bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	bar->setIconSize({20, 20});
	bar->addAction(m_write);
	bar->addAction(m_form);
	bar->addSeparator();
	bar->addAction(m_reply);
	bar->addAction(m_forward);
	bar->addAction(m_delete);
	bar->addSeparator();
	bar->addAction(m_book);
	bar->addAction(m_internetAct);
	auto *gap = new QWidget;
	gap->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
	bar->addWidget(gap);
	m_search = new QLineEdit;
	m_search->setPlaceholderText(tr("Search messages"));
	m_search->setAccessibleName(tr("Search messages"));
	m_search->setClearButtonEnabled(true);
	m_search->setFixedWidth(220);
	bar->addWidget(m_search);
	addToolBar(bar);
	setContextMenuPolicy(Qt::NoContextMenu);
	/* Mnemonics are for the menus only. */
	for (QAction *a : {m_write, m_reply, m_forward, m_delete, m_book})
		a->setIconText(a->text().remove('&'));
	m_form->setIconText(tr("New form"));
}

void MainWindow::buildCentre()
{
	m_split = new QSplitter(Qt::Vertical);
	m_split->setObjectName("panelSplit");
	m_split->setChildrenCollapsible(false);
	m_split->addWidget(m_mail);
	m_split->addWidget(m_panel);
	m_split->setStretchFactor(0, 1);     /* A bigger window is for mail; the panel keeps its height. */
	m_split->setStretchFactor(1, 0);
	m_split->handle(1)->setToolTip(tr("Drag to resize the radio panel"));
	auto *centre = new QWidget;
	auto *all = new QVBoxLayout(centre);
	all->setContentsMargins(0, 0, 0, 0);
	all->setSpacing(0);
	all->addWidget(m_strip);
	all->addWidget(m_split, 1);
	setCentralWidget(centre);
}

void MainWindow::connectMail()
{
	connect(m_mail, &MailView::changed, this, &MainWindow::enableMailActions);
	connect(m_mail, &MailView::messageMenu, m_messageMenu, [this](const QPoint &p) { m_messageMenu->popup(p); });
	connect(m_mail, &MailView::outboxCounted, this, [this](int n) {
		m_waiting = n;
		updateSession();
	});
	connect(m_search, &QLineEdit::textChanged, m_mail, &MailView::search);
	connect(m_forms, &MailForms::said, this, [this](const QString &news) { statusBar()->showMessage(news, 6000); });
}

void MainWindow::connectSession()
{
	connect(m_panel, &RadioPanel::connectPressed, this, &MainWindow::connectNow);
	connect(m_panel, &RadioPanel::stopPressed, m_session, &Session::stop);
	connect(m_panel, &RadioPanel::skipPressed, m_session, &Session::skip);
	connect(m_panel, &RadioPanel::findPressed, this, &MainWindow::findGateway);
	connect(m_panel, &RadioPanel::headersFirstChanged, this, [this](bool on) {
		m_settings.headersFirst = on;
		m_settings.save();
		reloadPat();
	});
	connect(m_session, &Session::changed, this, &MainWindow::updateSession);
	connect(m_session, &Session::starting, this, [this] { m_signal.clear(); });
	connect(m_session, &Session::gatewaysChanged, this,
		[this] { m_panel->setGateways(m_log, m_settings.modemKey()); });
	connect(m_session, &Session::called, m_map.get(), &MapWindow::finished);
	/* That call was heard too, and is in the line about how it went. */
	connect(m_session, &Session::callOver, this, [this] { m_heard.clear(); });
	connect(m_session, &Session::over, this, &MainWindow::sessionOver);
	connect(m_session, &Session::result, m_strip, &ResultStrip::showResult);
}

void MainWindow::connectStation()
{
	connect(m_station, &Station::logged, &m_live, &LiveLog::add);
	connect(m_station, &Station::started, this, [this] {
		m_pat->start(m_station->patPort());
		if (m_station->telemetryPort())
			m_telemetry->start("127.0.0.1", m_station->telemetryPort());
	});
	connect(m_station, &Station::modemUp, this, [this] {
		setModem(true, {});
		/* Pat looks for the radio's frequency control only when it
		 * starts, so it has to look again now. */
		reloadPat();
		/* The modem went away during a session and is back. Pat has not
		 * noticed and would wait for the rest of it forever. */
		if (const SessionState &s = m_session->state(); s.answered && !s.internet && !s.idle())
			m_station->restartPat();
	});
	connect(m_station, &Station::modemDown, this, [this](const QString &why) { setModem(false, why); });
	connect(m_station, &Station::notListening, this, [this](const QString &why) {
		m_panel->waterfall()->setMessage(why);
		if (!m_settings.startsDirewolf())
			m_panel->clearLevel();
	});
	connect(m_station, &Station::frequency, this, &MainWindow::onFrequency);
	connect(m_station, &Station::packetLevel, m_panel, &RadioPanel::setPacketLevel);
	connect(m_station, &Station::patFailed, this, [this](const QString &why) {
		m_mail->reader()->explain(why);
		if (isVisible())
			QMessageBox::warning(this, windowTitle(), why);
	});
	connect(m_pat, &PatClient::readyChanged, this, &MainWindow::onPatReady);
	connect(m_pat, &PatClient::becameQuiet, this, [this] {
		if (std::exchange(m_reloadWhenQuiet, false))
			reloadPat();
	});
	connect(m_pat, &PatClient::mailboxChanged, m_mail, &MailView::refresh);
}

void MainWindow::connectTelemetry()
{
	connect(m_telemetry, &PanelSource::connectionChanged, this, [this](bool up) {
		if (up)
			m_panel->waterfall()->setGeometryOf(m_telemetry->bins(), m_telemetry->firstBin(),
							    m_telemetry->binHz());
	});
	/* While a separate modem is down, the panel says why, though Post73 may still hear the radio. */
	connect(m_telemetry, &PanelSource::spectrum, this, [this](const SpectrumRow &r) {
		if (m_modemUp || !m_settings.listens())
			m_panel->waterfall()->addRow(r);
	});
	connect(m_telemetry, &PanelSource::audioLevel, this, [this](float rms, float peak) {
		/* Dire Wolf measures each packet, which says more than the noise between them. */
		if (!m_settings.startsDirewolf() && (m_modemUp || !m_settings.listens()))
			m_panel->setLevel(rms, peak);
	});
	connect(m_telemetry, &PanelSource::status, this, [this](const LinkStatus &s) {
		if (!m_settings.listens())         /* Only ARDOP knows whether the channel is in use. */
			m_status->setChannel(s);
	});
	connect(m_telemetry, &PanelSource::heard, this, [this](const HeardFrame &f) {
		const QDateTime now = QDateTime::currentDateTime();
		m_heard.add(f, now);
		if (f.from.isEmpty())              /* Others have a frame of their own. */
			m_signal.add(f, now);
		updateSession();
	});
	connect(m_telemetry, &PanelSource::frame, this, &MainWindow::onFrame);
	m_heardTimer.setInterval(5000);
	connect(&m_heardTimer, &QTimer::timeout, this, [this] {
		if (!m_heard.isEmpty() && m_session->state().idle())
			updateSession();
		else
			updateSignals();
	});
	m_heardTimer.start();
}

/* --- starting up and settings ---------------------------------------------- */

void MainWindow::begin()
{
	if (!m_settings.complete()) {
		m_station->importFromPat(&m_settings);
		editSettings(true);
		if (!m_settings.complete()) {
			setModem(false, tr("Not set up"));
			m_mail->reader()->explain(tr("To get started, enter your callsign in File > Settings."));
		}
	} else {
		applySettings();
		m_map->restore();
	}
	m_updates->checkQuietly();   /* Last, so that it doesn't come up under the guided setup. */
}

void MainWindow::editSettings(bool guided, bool modems)
{
	SettingsDialog d(m_settings, m_station->hasPassword(), guided, m_finder ? static_cast<QWidget *>(m_finder) : this);
	connect(&d, &SettingsDialog::tryRadio, this, [this, &d] { useSettings(d); });
	connect(m_station, &Station::modemUp, &d, [&d] { d.showModem(true, {}); });
	connect(m_station, &Station::modemDown, &d, [&d](const QString &why) { d.showModem(false, why); });
	connect(m_station, &Station::frequency, &d, &SettingsDialog::showFrequency);
	connect(m_telemetry, &PanelSource::audioLevel, &d, [this, &d] { d.showLevel(m_panel->levelText()); });
	connect(m_station, &Station::packetLevel, &d, [this, &d] { d.showLevel(m_panel->levelText()); });
	if (modems)
		d.showModems();
	if (d.exec() == QDialog::Accepted && !guided)
		useSettings(d);              /* The guided setup has used them already. */
}

void MainWindow::useSettings(const SettingsDialog &d)
{
	m_settings = d.settings();
	m_settings.save();
	/* Another station may have called while the window was open. */
	m_applyLater = !m_session->state().idle();
	if (!m_applyLater)
		applyWhenQuiet();
	if (!d.newPassword().isEmpty()) {
		m_station->setPassword(d.newPassword());
		reloadPat();
	}
}

/* The modems that are turned on. The radio panel has the same menu. */
void MainWindow::fillModemMenu()
{
	m_modemMenu->clear();
	for (Settings::Modem m : std::as_const(m_settings.modems)) {
		QAction *a = add(m_modemMenu, Settings::modemTitle(m), [this, m] { switchModem(m); });
		a->setCheckable(true);
		a->setChecked(m == m_settings.modem);
		m_modemChoice->addAction(a);
	}
	m_modemMenu->addSeparator();
	add(m_modemMenu, tr("&Set up modems\u2026"), [this] { editSettings(false, true); });
}

void MainWindow::switchModem(Settings::Modem m)
{
	if (m == m_settings.modem || !m_session->state().idle())
		return;
	m_station->note(QStringLiteral("Switching to %1").arg(Settings::modemTitle(m)));
	m_settings.modem = m;
	m_settings.save();
	applyWhenQuiet();
}

void MainWindow::applyWhenQuiet()
{
	if (m_idUntil.hasExpired()) {
		applySettings();
		return;
	}
	const QString why = tr("Waiting for your station ID to go out");
	setModem(false, why);
	m_status->setRadio(false, why);
	showRadioNames();
	m_applyTimer.start(int(m_idUntil.remainingTime()));
}

void MainWindow::showRadioNames()
{
	QString radio = m_settings.radioName();
	if (m_settings.packet())
		radio = tr("%1 baud").arg(m_settings.packetBaud);
	m_panel->setRadio(Settings::modemTitle(m_settings.modem), radio);
}

void MainWindow::applySettings()
{
	m_applyTimer.stop();
	/* Later, because this may be running from that menu. */
	QTimer::singleShot(0, this, &MainWindow::fillModemMenu);
	setWindowTitle(tr("%1: %2").arg(AppVersion::own().title(), m_settings.callsign));
	m_map->useSettings(m_settings);
	showRadioNames();
	m_panel->setGateways(m_log, m_settings.modemKey());
	setModem(false, m_settings.packet() ? tr("Starting Dire Wolf") : tr("Starting the modem"));
	QGuiApplication::setOverrideCursor(Qt::WaitCursor);
	m_station->start(m_settings);
	QGuiApplication::restoreOverrideCursor();
	m_mail->loadFolders();              /* Another callsign has other mail. */
	m_mail->refresh();
}

/* Pat reads its settings when it starts. It is not restarted during a session, or
 * while it is busy with something else such as saving a message. */
void MainWindow::reloadPat()
{
	if (!m_session->state().idle() || !m_settings.complete()) {
		m_reloadLater = !m_session->state().idle();
		return;
	}
	m_station->writePatConfig(m_settings);
	m_reloadWhenQuiet = !m_pat->quiet();
	if (!m_reloadWhenQuiet)
		m_station->restartPat();
}

void MainWindow::closeEvent(QCloseEvent *e)
{
	if (!m_session->state().idle()
	    && QMessageBox::question(this, windowTitle(),
				     tr("A session with %1 is in progress. End it and exit?").arg(m_session->state().gateway.call))
		       != QMessageBox::Yes) {
		e->ignore();
		return;
	}
	for (QWidget *w : QApplication::topLevelWidgets())
		if (auto *c = qobject_cast<ComposeWindow *>(w); c && !c->close()) {
			e->ignore();
			return;
		}
	QSettings geometry(Files::path("window.ini"), QSettings::IniFormat);
	geometry.setValue("geometry", saveGeometry());
	geometry.setValue("panel", m_split->saveState());
	hide();
	m_live.close();
	m_map->quit();
	m_pat->stop();
	m_station->stop();
	e->accept();
	QCoreApplication::quit();
}

/* --- calling --------------------------------------------------------------- */

void MainWindow::findGateway()
{
	Gateway here;
	here.dialKhz = double(m_hz) / 1000;
	/* Not everyone's antenna can follow the radio to another band. */
	GatewayDialog d(m_pat, &m_log, m_settings, m_settings.anyBand ? QString() : here.band(), this);
	m_finder = &d;
	updateSession();
	connect(&d, &GatewayDialog::tryAgain, this, [this] {
		if (m_session->state().idle())
			applySettings();
	});
	connect(&d, &GatewayDialog::settingsWanted, this, [this, &d] {
		const QString modem = m_settings.modemKey();
		editSettings(false);
		if (m_settings.modemKey() != modem)
			d.reject();             /* This list is for the other modem. */
	});
	connect(&d, &GatewayDialog::mapToggled, this, [this](bool on) {
		m_settings.showMap = on;
		m_settings.save();
	});
	Gateway g;
	const bool go = d.exec() == QDialog::Accepted && d.chosen(&g);
	m_panel->setGateways(m_log, m_settings.modemKey());         /* Favorites may have changed. */
	m_map->reload();                                            /* So may the list. */
	if (!go)
		return;
	m_log.use(g);
	m_panel->setGateways(m_log, m_settings.modemKey());
	connectNow();
}

void MainWindow::enterGateway()
{
	EnterGatewayDialog d(m_settings, m_hz, this);
	if (d.exec() != QDialog::Accepted)
		return;
	m_log.use(d.gateway());
	m_panel->setGateways(m_log, m_settings.modemKey());
}

void MainWindow::connectNow()
{
	if (!m_session->state().idle() || !m_session->canConnect())
		return;
	Gateway g;
	if (!m_panel->currentGateway(&g))
		findGateway();
	else if (!g.packet() || tunedByHand(g))
		m_session->start(g);
}

bool MainWindow::tunedByHand(const Gateway &g)
{
	if (g.bandwidth != m_settings.packetBaud) {
		QMessageBox::information(this, windowTitle(),
			tr("%1 uses %2 baud, and Post73 is set to %3. You can change the packet speed in File > Settings.")
				.arg(g.call).arg(g.bandwidth).arg(m_settings.packetBaud));
		return false;
	}
	const auto hz = quint64(std::llround(g.dialKhz * 1000));
	if (hz == m_hz)
		return true;
	QMessageBox b(QMessageBox::NoIcon, windowTitle(), tr("Tune your radio to %1 MHz FM.").arg(g.frequency()),
		      QMessageBox::Cancel, this);
	b.setInformativeText(tr("Post73 can't tune the radio for packet, so check the frequency before it transmits."));
	QPushButton *call = b.addButton(tr("It's tuned, call %1").arg(g.call), QMessageBox::AcceptRole);
	b.setDefaultButton(call);
	b.exec();
	/* Something may have happened in the meantime, such as a station calling here. */
	if (b.clickedButton() != call || !m_session->state().idle() || !m_session->canConnect())
		return false;
	m_station->tunedByHand(hz);
	return true;
}

void MainWindow::sessionOver()
{
	const bool reload = std::exchange(m_reloadLater, false);
	if (!m_session->state().internet)
		m_idUntil.setRemainingTime(Station::kIdMs);
	if (std::exchange(m_applyLater, false))
		applyWhenQuiet();
	else if (reload)
		reloadPat();
	m_mail->refresh();
	updateSession();
}

/* --- the radio, and what is shown of it ------------------------------------ */

void MainWindow::onFrequency(quint64 hz)
{
	if (hz != m_hz) {
		m_heard.clear();
		m_signal.clear();
		m_station->note(hz ? QStringLiteral("The radio is on %1 MHz").arg(frequencyText(hz))
				   : QStringLiteral("The frequency is not known"));
		updateSignals();
	}
	m_hz = hz;
	m_session->setFrequency(hz);
	m_panel->setFrequency(hz);
	m_map->setFrequency(hz);
}

void MainWindow::onPatReady(bool ready)
{
	if (std::exchange(m_patUp, ready) != ready)
		m_station->note(ready ? "Pat is ready" : "Pat is not ready");
	if (ready)
		m_mail->refresh();
	else
		m_session->patGone();
	updateSession();
}

/* Named as in the protocol, which is what anyone reading this along with another
 * program's log needs. */
void MainWindow::onFrame(const FrameRecord &f)
{
	if (m_session->state().idle() && f.frameType >= ARDOP_FT_CON_REQ_MIN
	    && f.frameType <= ARDOP_FT_CON_REQ_MAX)
		m_signal.clear();          /* A new contact begins. */
	/* Outside a session, noise can pass for the start of a frame. */
	if (f.direction != FrameRecord::Unreadable || !m_session->state().idle())
		m_signal.add(f, QDateTime::currentDateTime());
	updateSignals();

	const ardop_frame_spec *spec = ardop_frame_spec_for(f.frameType);
	QString line = QString::fromLatin1(spec ? spec->name : "?");
	if (f.frameType <= ARDOP_FRAME_DATA_NAK_MAX || f.frameType >= ARDOP_FRAME_DATA_ACK_MIN)
		line += QStringLiteral(", reporting quality %1").arg(ardop_quality_from_type(f.frameType));
	if (f.direction == FrameRecord::Sent)
		line = "Sent " + line;
	else
		line = QStringLiteral("%1 %2, S/N %3 dB")
			       .arg(f.direction == FrameRecord::Received ? "Received" : "Could not read", line).arg(f.sn);
	if (f.direction == FrameRecord::Received && f.quality > 0)      /* The shortest ones have none. */
		line += QStringLiteral(", quality %1").arg(f.quality);
	m_station->log(QStringLiteral("Modem"), line);
}

void MainWindow::setModem(bool up, const QString &why)
{
	m_modemUp = up;
	m_session->setModemUp(up);
	if (std::exchange(m_modemWhy, why) != why && !why.isEmpty())
		m_station->note(why);
	QString radio = tr("Radio not connected");
	if (up)
		radio = m_settings.packet() ? tr("Dire Wolf running") : tr("Radio connected");
	else if (m_station->radioUp())
		radio = tr("%1 not running").arg(m_settings.modemName());
	m_status->setRadio(up, radio);
	QString message = tr("No signal display with %1").arg(m_settings.modemName());
	if (!up)
		message = why;
	else if (m_settings.modem == Settings::Modem::Ardop || m_settings.listens())
		message = tr("Waiting for receive audio");
	else if (m_station->mercuryWindow())
		message = tr("The waterfall is in Mercury's window");
	else if (m_settings.packet())
		message = tr("No waterfall with packet. See what Dire Wolf hears in Tools > Live log");
	m_panel->waterfall()->setMessage(message);
	m_panel->clearLevel();
	updateSession();
}

/* Where the session stands, on the map. */
static void showOnMap(MapWindow *map, const SessionState &s, const QString &session)
{
	using S = RadioPanel::Session;
	using P = MapWindow::Phase;
	if (s.phase == S::None || s.internet) {        /* The internet has no place on it. */
		const bool say = s.phase != S::None || s.answering;
		map->setSession(P::Idle, {}, say ? session : QString());
		return;
	}
	P phase = P::Calling;
	if (s.phase == S::Connected || (s.phase == S::Ending && s.answered))
		phase = P::Connected;
	else if (s.phase == S::Ending)
		phase = P::Ending;
	else if (s.settling)
		phase = P::Next;
	else if (s.waiting)
		phase = P::Waiting;
	QString text = session;
	if (phase == P::Waiting)
		text += MainWindow::tr(". Waiting for a clear channel\u2026");
	else if (s.phase == S::Connected && !s.progress.isEmpty())
		text += ". " + s.progress;
	map->setSession(phase, s.gateway, text);
}

void MainWindow::updateSession()
{
	const SessionState &s = m_session->state();
	m_panel->setSession(s.phase, m_session->canConnect(), s.internet);
	m_panel->setSkip(m_session->canSkip() || s.skipping, m_session->canSkip());
	enableActions();

	const SessionWords words = SessionWords::of(s, m_waiting, m_settings.callsign);
	QString note = words.note;
	m_panel->setActivity(words.card);
	m_status->setSession(words.session);
	const QString tip = s.idle() && !m_heard.isEmpty() ? addHeard(&note) : QString();
	m_panel->setNote(words.card.headline.isEmpty() ? note : QString(), tip);
	if (s.internet && !s.idle())
		m_strip->showResult(note, false);
	updateSignals();
	if (std::exchange(m_lastState, words.session) != words.session)
		m_station->note(words.session);
	const QDateTime last = m_log.lastConnected();
	m_status->setLast(last.isValid()
		? tr("Last connected %1 at %2").arg(whenText(last, false), last.toString("HH:mm"))
		: QString());
	showOnMap(m_map.get(), s, words.session);
}

void MainWindow::updateSignals()
{
	using P = RadioPanel::Session;
	const SessionState &s = m_session->state();
	/* Dire Wolf doesn't measure this. */
	const bool talking = !s.internet && !m_settings.packet()
			     && (s.phase == P::Connected || (s.phase == P::Ending && s.answered));
	if (!talking && m_signal.old(QDateTime::currentDateTime()))
		m_panel->setSignals({}, {}, false);
	else
		m_panel->setSignals(m_signal.received(), m_signal.reported(), talking || !m_signal.reported().isEmpty());
}

void MainWindow::enableActions()
{
	const bool idle = m_session->state().idle();
	if (m_finder)
		m_finder->setRadio(m_session->canConnect(), m_modemUp ? QString() : m_modemWhy + tr(". Post73 will keep trying."));
	m_connectAct->setEnabled(idle && m_session->canConnect());
	m_stopAct->setEnabled(!idle);
	m_skipAct->setEnabled(m_session->canSkip());
	m_internetAct->setEnabled(idle && m_pat->ready());
	m_findAct->setEnabled(idle && m_pat->ready());
	m_enterAct->setEnabled(idle);
	m_settingsAct->setEnabled(idle);
	m_guideAct->setEnabled(idle);
	m_modemMenu->setEnabled(idle);
	m_answerAct->setEnabled(m_pat->ready() && (idle || m_session->state().incoming));
}

void MainWindow::enableMailActions()
{
	const MailView::Folder f = m_mail->folder();
	MailMessage m;
	const bool one = m_mail->selected(&m), loaded = one && m_mail->reader()->open().mid == m.mid;
	const bool any = !m_mail->selection().isEmpty(), kept = f != MailView::Outbox && f != MailView::Drafts;
	const bool mine = m_mail->reader()->open().from.compare(m_settings.callsign, Qt::CaseInsensitive) == 0;
	m_reply->setEnabled(loaded && kept && f != MailView::Sent && !mine);
	m_replyAll->setEnabled(m_reply->isEnabled());
	m_forward->setEnabled(loaded && f != MailView::Drafts);
	m_asNew->setEnabled(m_forward->isEnabled());
	m_addSender->setEnabled(m_reply->isEnabled());
	m_saveAct->setEnabled(loaded);
	if (m_printAct)
		m_printAct->setEnabled(loaded);
	m_delete->setEnabled(any);
	/* Out of the outbox it would never be sent, without a word. */
	m_archive->setEnabled(any && kept && f != MailView::Archive);
	m_moveMenu->setEnabled(any && kept);
	m_unread->setEnabled(any && kept && f != MailView::Sent);
}

/* Adds who else is on the frequency. The answer is the longer list, for the tooltip. */
QString MainWindow::addHeard(QString *note)
{
	const QDateTime now = QDateTime::currentDateTime();
	const QString heard = m_heard.text(now, m_settings.callsign);
	if (!heard.isEmpty())
		*note += (note->isEmpty() ? "" : "\n") + heard;
	if (std::exchange(m_lastHeard, heard) != heard && !heard.isEmpty())
		m_station->note(heard);
	return m_heard.history(now);
}
