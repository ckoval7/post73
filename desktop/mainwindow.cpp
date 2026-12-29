/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "mainwindow.h"
#include "mapwindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFontDatabase>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSplitter>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyledItemDelegate>
#include <QPainter>
#include <QTimer>
#include <QToolBar>
#include <QUrl>
#include <QVBoxLayout>
#include <QXmlStreamReader>
#include <cmath>
#include <utility>
#ifdef HAVE_PRINTING
#include <QPrintDialog>
#include <QPrinter>
#include <QTextDocument>
#endif

#include "addressbook.h"
#include "composewindow.h"
#include "formsdialog.h"
#include "gatewaydialog.h"
#include "logdialog.h"
#include "mailfolders.h"
#include "requestdialog.h"
#include "settingsdialog.h"

extern "C" {
#include "codec/frame.h"
#include "link/quality.h"
}

namespace {
constexpr int CountRole = Qt::UserRole + 1;

/* A folder row: icon, name, and the number waiting at the right. */
class FolderDelegate : public QStyledItemDelegate {
public:
	using QStyledItemDelegate::QStyledItemDelegate;
	QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override { return {180, 36}; }
	void paint(QPainter *p, const QStyleOptionViewItem &o, const QModelIndex &i) const override
	{
		p->save();
		p->setRenderHint(QPainter::Antialiasing);
		const QRect r = o.rect.adjusted(0, 1, 0, -1);
		const bool on = o.state & QStyle::State_Selected;
		if (on || (o.state & QStyle::State_MouseOver)) {
			p->setPen(Qt::NoPen);
			p->setBrush(on ? QColor(0xd9, 0xe6, 0xf4) : QColor(0xe9, 0xee, 0xf3));
			p->drawRoundedRect(r, 4, 4);
		}
		if (on && (o.state & QStyle::State_HasFocus)) {
			p->setPen(QColor(0x1b, 0x5a, 0x9e));
			p->setBrush(Qt::NoBrush);
			p->drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
		}
		i.data(Qt::DecorationRole).value<QIcon>().paint(p, QRect(r.x() + 10, r.y() + 7, 20, 20));
		QFont f = o.font;
		f.setWeight(on ? QFont::DemiBold : QFont::Normal);
		p->setFont(f);
		p->setPen(QColor(0x1d, 0x23, 0x29));
		const QRect name = r.adjusted(40, 0, i.data(CountRole).toInt() ? -40 : -8, 0);
		p->drawText(name, Qt::AlignVCenter, QFontMetrics(f).elidedText(i.data().toString(), Qt::ElideRight, name.width()));
		if (const int n = i.data(CountRole).toInt()) {
			f.setWeight(QFont::DemiBold);
			f.setPixelSize(13);
			p->setFont(f);
			p->setPen(QColor(0x1b, 0x5a, 0x9e));
			p->drawText(r.adjusted(0, 0, -10, 0), Qt::AlignVCenter | Qt::AlignRight, QString::number(n));
		}
		p->restore();
	}
};

/* Whole rows, without the dotted box around one cell. */
class RowDelegate : public QStyledItemDelegate {
public:
	using QStyledItemDelegate::QStyledItemDelegate;
	void initStyleOption(QStyleOptionViewItem *o, const QModelIndex &i) const override
	{
		QStyledItemDelegate::initStyleOption(o, i);
		o->state &= ~QStyle::State_HasFocus;
	}
};

QString quoted(const MailMessage &m)
{
	QString out = QCoreApplication::translate("MainWindow", "\n\nOn %1, %2 wrote:\n")
			      .arg(QLocale().toString(m.date, "MMM d yyyy HH:mm"), m.from);
	for (const QString &line : m.body.trimmed().split('\n'))
		out += "> " + line + '\n';
	return out;
}

QString prefixed(const QString &prefix, const QString &subject)
{
	return subject.startsWith(prefix, Qt::CaseInsensitive) ? subject : prefix + ' ' + subject;
}
}

MainWindow::MainWindow() : m_settings(Settings::load())
{
	m_station = new Station(this);
	m_pat = new PatClient(this);
	m_telemetry = new TelemetryClient(this);

	m_map = std::make_unique<MapWindow>(m_pat, &m_log);
	m_map->useSettings(m_settings);

	setWindowTitle(tr("Post73"));
	resize(1280, 820);
	setMinimumSize(980, 620);
	buildMenus();
	buildCentre();
	connectStation();

	m_panel->setHeadersFirst(m_settings.headersFirst);
	m_panel->setGateways(m_log, m_settings.modemKey());
	setModem(false, tr("Starting the modem"));
	m_folders->setCurrentRow(Inbox);
	updateActions();
	updateSession();

	const QSettings geometry(Files::path("window.ini"), QSettings::IniFormat);
	restoreGeometry(geometry.value("geometry").toByteArray());
	m_split->restoreState(geometry.value("panel").toByteArray());
}

MainWindow::~MainWindow() = default;

void MainWindow::buildMenus()
{
	auto icon = [](const char *n) { return QIcon(QStringLiteral(":/icons/%1.svg").arg(QLatin1String(n))); };
	auto add = [this](QMenu *m, const QString &text, auto slot, const QKeySequence &key = {}) {
		QAction *a = m->addAction(text);
		a->setShortcut(key);
		connect(a, &QAction::triggered, this, slot);
		return a;
	};

	QMenu *file = menuBar()->addMenu(tr("&File"));
	QAction *write = add(file, tr("&New message"), [this] { compose({}); }, QKeySequence::New);
	write->setIcon(icon("new"));
	QAction *form = add(file, tr("New &form\u2026"), [this] { newForm(); }, QKeySequence("Ctrl+Shift+N"));
	form->setIcon(icon("form"));
	form->setToolTip(tr("Fill in a Winlink form, such as ICS-213 or a check-in"));
	file->addSeparator();
	add(file, tr("New f&older\u2026"), [this] { newFolder(); });
	file->addSeparator();
	m_saveAct = add(file, tr("Save message &as\u2026"), [this] { saveMessage(); }, QKeySequence::Save);
#ifdef HAVE_PRINTING
	m_printAct = add(file, tr("&Print\u2026"), [this] { printMessage(); }, QKeySequence::Print);
#endif
	file->addSeparator();
	m_settingsAct = add(file, tr("&Settings\u2026"), [this] { editSettings(false); }, QKeySequence("Ctrl+,"));
	file->addSeparator();
	add(file, tr("E&xit"), [this] { close(); }, QKeySequence::Quit);

	QMenu *edit = menuBar()->addMenu(tr("&Edit"));
	add(edit, tr("&Copy"), [this] { m_text->copy(); }, QKeySequence::Copy);
	add(edit, tr("Select &all"), [this] {
		if (m_table->hasFocus()) {
			m_table->selectAll();
			return;
		}
		m_text->setFocus();
		m_text->selectAll();
	}, QKeySequence::SelectAll);
	edit->addSeparator();
	add(edit, tr("&Search messages"), [this] { m_search->setFocus(); m_search->selectAll(); }, QKeySequence::Find);

	QMenu *view = menuBar()->addMenu(tr("&View"));
	const QString names[] = {tr("&Inbox"), tr("&Outbox"), tr("&Sent"), tr("&Drafts"), tr("&Archive"), tr("D&eleted")};
	for (int i = 0; i < Own; i++)
		add(view, names[i], [this, i] { m_folders->setCurrentRow(i); }, QKeySequence(Qt::CTRL | Qt::Key(Qt::Key_1 + i)));
	view->addSeparator();
	add(view, tr("Gateway &map"), [this] { showMap(); }, QKeySequence("Ctrl+M"));
	view->addSeparator();
	add(view, tr("&Refresh"), [this] { refresh(); }, QKeySequence::Refresh);

	QMenu *message = menuBar()->addMenu(tr("&Message"));
	m_messageMenu = message;
	m_reply = add(message, tr("&Reply"), [this] { reply(false); }, QKeySequence("Ctrl+R"));
	m_reply->setIcon(icon("reply"));
	m_replyAll = add(message, tr("Reply to &all"), [this] { reply(true); }, QKeySequence("Ctrl+Shift+R"));
	m_forward = add(message, tr("&Forward"), [this] { forward(); }, QKeySequence("Ctrl+Shift+F"));
	m_forward->setIcon(icon("forward"));
	m_asNew = add(message, tr("Use as &new message"), [this] { editAsNew(); });
	m_addSender = add(message, tr("Add &sender to the address book\u2026"), [this] { addSender(); });
	message->addSeparator();
	m_archive = add(message, tr("Move to Ar&chive"), [this] { moveSelected("archive"); }, QKeySequence("Ctrl+E"));
	m_moveMenu = message->addMenu(tr("&Move to"));
	connect(m_moveMenu, &QMenu::aboutToShow, this, &MainWindow::fillMoveMenu);
	m_unread = add(message, tr("Mark as &unread"), [this] { markUnread(); }, QKeySequence("Ctrl+U"));
	m_delete = add(message, tr("&Delete"), [this] { removeSelected(); }, QKeySequence::Delete);
	m_delete->setIcon(icon("delete"));

	QMenu *radio = menuBar()->addMenu(tr("&Radio"));
	m_connectAct = add(radio, tr("&Connect"), [this] { connectNow(); }, QKeySequence("F9"));
	m_stopAct = add(radio, tr("&Stop"), [this] { stopSession(); }, QKeySequence("Ctrl+."));
	radio->addSeparator();
	m_findAct = add(radio, tr("&Find a gateway\u2026"), [this] { findGateway(); }, QKeySequence("Ctrl+G"));
	m_enterAct = add(radio, tr("&Enter a station\u2026"), [this] { enterGateway(); });

	radio->addSeparator();
	m_answerAct = radio->addAction(tr("&Answer calls from other stations"));
	m_answerAct->setCheckable(true);
	connect(m_answerAct, &QAction::toggled, this, &MainWindow::setAnswering);

	radio->addSeparator();
	m_internetAct = add(radio, tr("Get mail over the &internet"), [this] { connectInternet(); }, QKeySequence("Shift+F9"));
	m_internetAct->setIcon(icon("internet"));
	m_internetAct->setIconText(tr("Internet mail"));
	m_internetAct->setToolTip(tr("Send and receive over the internet, without the radio"));

	QMenu *tools = menuBar()->addMenu(tr("&Tools"));
	m_guideAct = add(tools, tr("&Guided setup\u2026"), [this] { editSettings(true); });
	QAction *book = add(tools, tr("&Address book"), [this] { openAddressBook(); }, QKeySequence("Ctrl+B"));
	book->setIcon(icon("contacts"));
	tools->addSeparator();
	add(tools, tr("&Request weather and bulletins\u2026"), [this] { request(); });
	add(tools, tr("Send &position report\u2026"), [this] { sendPosition(); });
	add(tools, tr("&Delete a position report\u2026"), [this] { deletePosition(); });
	add(tools, tr("&Message log (ICS-309)\u2026"), [this] { messageLog(); });
	tools->addSeparator();
	add(tools, tr("&Live log"), [this] { showLog(); }, QKeySequence("Ctrl+L"));
	add(tools, tr("Open the lo&g folder"),
	    [] { QDesktopServices::openUrl(QUrl::fromLocalFile(Files::path(QString()))); });

	QMenu *help = menuBar()->addMenu(tr("&Help"));
	add(help, tr("&About Post73"), [this] { about(); });

	auto *bar = new QToolBar(tr("Toolbar"));
	bar->setMovable(false);
	bar->setContextMenuPolicy(Qt::PreventContextMenu);
	bar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
	bar->setIconSize({20, 20});
	bar->addAction(write);
	bar->addAction(form);
	bar->addSeparator();
	bar->addAction(m_reply);
	bar->addAction(m_forward);
	bar->addAction(m_delete);
	bar->addSeparator();
	bar->addAction(book);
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
	for (QAction *a : {write, m_reply, m_forward, m_delete, book})
		a->setIconText(a->text().remove('&'));
	form->setIconText(tr("New form"));
}

void MainWindow::about()
{
	QMessageBox b(this);
	b.setWindowTitle(tr("About Post73"));
	b.setIconPixmap(windowIcon().pixmap(64, 64));
	b.setTextFormat(Qt::RichText);
	b.setText(tr("<h3>Post73 %1</h3><p>%2</p><p>Credits</p>")
			  .arg(QStringLiteral(APP_VERSION), QStringLiteral(APP_TAGLINE).toHtmlEscaped()));
	b.setInformativeText(
		tr("<p><b>Pat</b> handles your Winlink mail. Martin Hebnes Pedersen LA5NTA and other contributors "
		   "developed Pat. It comes with Post73, and you don't have to set it up. "
		   "<a href='https://getpat.io'>getpat.io</a></p>"
		   "<p><b>ARDOP</b> was created by Rick Muething KN6KB. The Post73 modem is based on "
		   "<a href='https://github.com/rfb/ardopb'>ardopb</a> by Ryan Barber, which comes from "
		   "<a href='https://github.com/pflarue/ardop'>ardopcf</a> by Peter LaRue AI7YN and "
		   "ardopc by John Wiseman G8BPQ.</p>"
		   "<p><b>Mercury</b> is a modem by Rhizomatica. To use it instead of ARDOP, install it "
		   "separately. <a href='https://github.com/Rhizomatica/mercury'>github.com/Rhizomatica/mercury</a></p>"
		   "<p>The window uses <b>Qt</b> %1, \u00a9 The Qt Company Ltd. and other contributors, "
		   "under the GNU LGPL version 3. <a href='https://www.qt.io'>qt.io</a></p>"
		   "<p>The gateway map uses free public domain data from <b>Natural Earth</b>. "
		   "<a href='https://www.naturalearthdata.com'>naturalearthdata.com</a></p>"
		   "<p>Pat, the ARDOP modems and Post73 use the MIT License. Winlink and these projects "
		   "didn't create Post73 and don't endorse it.</p>").arg(QLatin1String(qVersion())));
	auto *licenses = b.addButton(tr("Licenses"), QMessageBox::ActionRole);
	b.addButton(QMessageBox::Close);
	b.setDefaultButton(QMessageBox::Close);
	b.exec();
	if (b.clickedButton() != licenses)
		return;

	QFile f(QCoreApplication::applicationDirPath() + "/licenses/licenses.txt");
	QDialog d(this);
	d.setWindowTitle(tr("Credits and licenses"));
	d.resize(760, 600);
	auto *text = new QPlainTextEdit;
	text->setReadOnly(true);
	text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
	text->setPlainText(f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll())
						       : tr("Couldn't open the license file. You can find it in every "
							    "release at github.com/ckoval7/post73"));
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
	connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
	auto *l = new QVBoxLayout(&d);
	l->setContentsMargins(20, 16, 20, 16);
	l->setSpacing(12);
	l->addWidget(text);
	l->addWidget(buttons);
	d.exec();
}

void MainWindow::buildCentre()
{
	m_folders = new QListWidget;
	m_folders->setObjectName("folders");
	m_folders->setAccessibleName(tr("Folders"));
	m_folders->setFixedWidth(200);
	m_folders->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_folders->setItemDelegate(new FolderDelegate(this));
	m_folders->setMouseTracking(true);
	const struct { const char *icon; QString name; } folders[] = {
		{"inbox", tr("Inbox")}, {"outbox", tr("Outbox")}, {"sent", tr("Sent")},
		{"drafts", tr("Drafts")}, {"archive", tr("Archive")}, {"delete", tr("Deleted")}};
	for (const auto &f : folders)
		m_folders->addItem(new QListWidgetItem(
			QIcon(QStringLiteral(":/icons/%1.svg").arg(QLatin1String(f.icon))), f.name));

	m_folders->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(m_folders, &QListWidget::customContextMenuRequested, this, &MainWindow::folderMenu);

	m_model = new MailModel(this);
	m_filter = new QSortFilterProxyModel(this);
	m_filter->setSourceModel(m_model);
	m_filter->setSortRole(MailModel::SortRole);
	m_filter->setFilterRole(MailModel::SearchRole);
	m_filter->setFilterCaseSensitivity(Qt::CaseInsensitive);
	m_table = new QTableView;
	m_table->setModel(m_filter);
	m_table->setAccessibleName(tr("Messages"));
	m_table->setItemDelegate(new RowDelegate(this));
	m_table->setShowGrid(false);
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
	m_table->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(m_table, &QTableView::customContextMenuRequested, this, [this](const QPoint &p) {
		if (m_table->indexAt(p).isValid())
			m_messageMenu->popup(m_table->viewport()->mapToGlobal(p));
	});
	m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_table->setTabKeyNavigation(false);
	m_table->setSortingEnabled(true);
	m_table->sortByColumn(MailModel::When, Qt::DescendingOrder);
	m_table->verticalHeader()->hide();
	m_table->verticalHeader()->setDefaultSectionSize(34);
	QHeaderView *h = m_table->horizontalHeader();
	h->setHighlightSections(false);
	h->setSectionResizeMode(MailModel::Who, QHeaderView::Interactive);
	h->setSectionResizeMode(MailModel::Subject, QHeaderView::Stretch);
	h->setSectionResizeMode(MailModel::When, QHeaderView::Interactive);
	h->setSectionResizeMode(MailModel::Size, QHeaderView::Fixed);
	h->resizeSection(MailModel::Who, 215);
	h->resizeSection(MailModel::When, 190);
	h->resizeSection(MailModel::Size, 110);

	m_subject = new QLabel;
	m_subject->setObjectName("readerSubject");
	m_subject->setWordWrap(true);
	m_subject->setTextFormat(Qt::PlainText);
	m_subject->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_meta = new QLabel;
	m_meta->setProperty("role", "caption");
	m_meta->setWordWrap(true);
	m_meta->setTextFormat(Qt::PlainText);
	m_meta->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_text = new QTextBrowser;
	m_text->setAccessibleName(tr("Message text"));
	m_text->document()->setDocumentMargin(0);
	m_files = new QWidget;
	new QHBoxLayout(m_files);
	m_files->layout()->setContentsMargins(0, 0, 0, 0);
	m_empty = new QLabel;
	m_empty->setProperty("role", "caption");
	m_empty->setAlignment(Qt::AlignCenter);
	m_empty->setWordWrap(true);
	m_reader = new QWidget;
	m_reader->setObjectName("reader");
	auto *r = new QVBoxLayout(m_reader);
	r->setContentsMargins(24, 18, 24, 12);
	r->setSpacing(10);
	r->addWidget(m_subject);
	r->addWidget(m_meta);
	r->addWidget(m_files);
	r->addWidget(m_text, 1);
	r->addWidget(m_empty, 1);

	auto *split = new QSplitter(Qt::Vertical);
	split->setChildrenCollapsible(false);
	split->addWidget(m_table);
	split->addWidget(m_reader);
	split->setSizes({200, 260});
	split->setStretchFactor(0, 2);
	split->setStretchFactor(1, 3);

	auto *mailBox = new QWidget;
	mailBox->setMinimumHeight(200);
	auto *mail = new QHBoxLayout(mailBox);
	mail->setContentsMargins(0, 0, 0, 0);
	mail->setSpacing(0);
	mail->addWidget(m_folders);
	mail->addWidget(split, 1);
	m_panel = new RadioPanel;
	auto *centre = new QWidget;
	auto *all = new QVBoxLayout(centre);
	all->setContentsMargins(0, 0, 0, 0);
	all->setSpacing(0);
	m_strip = new QWidget;
	m_strip->setObjectName("strip");
	m_strip->setAttribute(Qt::WA_StyledBackground);
	m_stripText = new QLabel;
	m_stripText->setTextFormat(Qt::PlainText);
	m_stripText->setWordWrap(true);
	m_stripClose = new QToolButton;
	m_stripClose->setText(QStringLiteral("\u2715"));
	m_stripClose->setToolTip(tr("Close"));
	m_stripClose->setAccessibleName(tr("Close"));
	connect(m_stripClose, &QToolButton::clicked, m_strip, &QWidget::hide);
	auto *strip = new QHBoxLayout(m_strip);
	strip->setContentsMargins(16, 4, 8, 4);
	strip->addWidget(m_stripText, 1);
	strip->addWidget(m_stripClose);
	m_strip->setMinimumHeight(40);
	m_strip->hide();
	all->addWidget(m_strip);
	m_split = new QSplitter(Qt::Vertical);
	m_split->setObjectName("panelSplit");
	m_split->setChildrenCollapsible(false);
	m_split->addWidget(mailBox);
	m_split->addWidget(m_panel);
	m_split->setStretchFactor(0, 1);     /* A bigger window is for mail; the panel keeps its height. */
	m_split->setStretchFactor(1, 0);
	m_split->handle(1)->setToolTip(tr("Drag to resize the radio panel"));
	all->addWidget(m_split, 1);
	setCentralWidget(centre);

	m_dot = new QLabel;
	m_dot->setObjectName("stationDot");
	m_dot->setFixedWidth(26);
	m_stRadio = new QLabel;
	m_stChannel = new QLabel;
	m_stSession = new QLabel;
	m_stLast = new QLabel;
	statusBar()->setSizeGripEnabled(false);
	statusBar()->addWidget(m_dot);
	statusBar()->addWidget(m_stRadio);
	statusBar()->addWidget(m_stChannel);
	statusBar()->addWidget(m_stSession, 1);
	statusBar()->addPermanentWidget(m_stLast);

	connect(m_folders, &QListWidget::currentRowChanged, this, [this] {
		m_keep.clear();
		clearReader();
		loadFolder();
	});
	connect(m_search, &QLineEdit::textChanged, this, [this](const QString &t) {
		m_filter->setFilterFixedString(t.trimmed());
		selectionChanged();
	});
	connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this,
		[this] { selectionChanged(); });
	connect(m_table, &QTableView::doubleClicked, this, [this] {
		MailMessage m;
		if (folder() == Drafts && selected(&m))
			compose(m);
	});
	connect(m_panel, &RadioPanel::connectPressed, this, &MainWindow::connectNow);
	connect(m_panel, &RadioPanel::stopPressed, this, &MainWindow::stopSession);
	connect(m_panel, &RadioPanel::findPressed, this, &MainWindow::findGateway);
	connect(m_panel, &RadioPanel::headersFirstChanged, this, [this](bool on) {
		m_settings.headersFirst = on;
		m_settings.save();
		reloadPat({});
	});
}

void MainWindow::connectStation()
{
	connectTimers();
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
		reloadPat({});
		/* The modem went away during a session and is back. Pat has not
		 * noticed and would wait for the rest of it forever. */
		if (m_answered && !m_internet && m_session != RadioPanel::Session::None)
			m_pat->reload({});
	});
	connect(m_station, &Station::modemDown, this, [this](const QString &why) { setModem(false, why); });
	connect(m_station, &Station::frequency, this, &MainWindow::onFrequency);
	connect(m_station, &Station::patFailed, this, [this](const QString &why) {
		m_empty->setText(why);
		if (isVisible())
			QMessageBox::warning(this, windowTitle(), why);
	});
	connectTelemetry();
	connectPat();
}

void MainWindow::connectTimers()
{
	m_settle.setSingleShot(true);
	m_settle.setInterval(3000);
	connect(&m_settle, &QTimer::timeout, this, [this] {
		if (canConnect())
			call();
		else
			sessionOver(false, {});
	});
	m_busyWait.setSingleShot(true);
	m_busyWait.setInterval(15000);
	connect(&m_busyWait, &QTimer::timeout, this, [this] {
		if (!m_trying || m_promptId.isEmpty())
			return;
		m_busySkip = true;
		m_pat->answerPrompt(m_promptId, "abort");
	});
}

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
	m_panel->setFrequency(hz);
}

void MainWindow::connectTelemetry()
{
	connect(m_telemetry, &PanelSource::connectionChanged, this, [this](bool up) {
		if (up)
			m_panel->waterfall()->setGeometryOf(m_telemetry->bins(), m_telemetry->firstBin(),
							    m_telemetry->binHz());
	});
	connect(m_telemetry, &PanelSource::spectrum, this, [this](const SpectrumRow &r) {
		m_panel->waterfall()->addRow(r);
	});
	connect(m_telemetry, &PanelSource::audioLevel, this,
		[this](float rms, float peak) { m_panel->setLevel(rms, peak); });
	connect(m_telemetry, &PanelSource::status, this, &MainWindow::onLink);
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
		if (!m_heard.isEmpty() && m_session == RadioPanel::Session::None)
			updateSession();
		else
			updateSignals();
	});
	m_heardTimer.start();
}

void MainWindow::connectPat()
{
	connect(m_pat, &PatClient::readyChanged, this, &MainWindow::onPatReady);
	connect(m_pat, &PatClient::mailboxChanged, this, &MainWindow::refresh);
	connect(m_pat, &PatClient::status, this, &MainWindow::onStatus);
	connect(m_pat, &PatClient::newMail, this, [this] { m_received++; });
	connect(m_pat, &PatClient::progress, this, &MainWindow::onProgress);
	connect(m_pat, &PatClient::prompt, this, &MainWindow::onPrompt);
	connect(m_pat, &PatClient::promptGone, this, [this](const QString &id) {
		if (id != m_promptId)
			return;
		m_promptId.clear();
		m_busyWait.stop();
		if (m_prompt)
			m_prompt->reject();
		updateSession();
	});
	connect(m_pat, &PatClient::logLine, this, &MainWindow::onPatLog);
}

void MainWindow::onPatReady(bool ready)
{
	if (std::exchange(m_patUp, ready) != ready)
		m_station->note(ready ? "Pat is ready" : "Pat is not ready");
	if (ready) {
		refresh();
	} else {
		m_listening = false;
		if (m_incoming)
			callOver();
	}
	updateSession();
}

void MainWindow::onProgress(const QJsonObject &p)
{
	const int total = p["bytes_total"].toInt();
	if (p["done"].toBool() || total <= 0) {
		m_progress.clear();
	} else {
		QString subject = p["subject"].toString();
		if (subject.isEmpty())
			subject = p["mid"].toString();
		const int percent = qBound(0, int(100.0 * p["bytes_transferred"].toInt() / total), 100);
		m_progress = (p["receiving"].toBool() ? tr("Receiving \u201c%1\u201d, %2%")
						     : tr("Sending \u201c%1\u201d, %2%"))
				     .arg(subject).arg(percent);
	}
	updateSession();
}

void MainWindow::onPatLog(const QString &l)
{
	/* " QSX " is Pat putting the radio back, never the reason a call ended. */
	if (m_session == RadioPanel::Session::None || l.contains(" QSX "))
		return;
	m_lastLog = l;
	static const QRegularExpression title("(Transmitting|Receiving) \\[(.*)\\] \\[offset \\d+\\]$");
	if (const auto m = title.match(l); m.hasMatch())
		(m.captured(1) == QLatin1String("Receiving") ? m_receivedTitle : m_sentTitle) = m.captured(2);
	PatClient::followReason(l, &m_farEnd);
}

/* --- starting up and settings ---------------------------------------------- */

void MainWindow::begin()
{
	if (!m_settings.complete()) {
		m_station->importFromPat(&m_settings);
		editSettings(true);
		if (!m_settings.complete()) {
			setModem(false, tr("Not set up"));
			m_empty->setText(tr("To get started, enter your callsign in File > Settings."));
			return;
		}
	} else {
		applySettings();
		m_map->restore();
	}
}

void MainWindow::editSettings(bool guided)
{
	SettingsDialog d(m_settings, m_station->hasPassword(), guided, m_finder ? static_cast<QWidget *>(m_finder) : this);
	connect(&d, &SettingsDialog::tryRadio, this, [this, &d] { useSettings(d); });
	connect(m_station, &Station::modemUp, &d, [&d] { d.showModem(true, {}); });
	connect(m_station, &Station::modemDown, &d, [&d](const QString &why) { d.showModem(false, why); });
	connect(m_station, &Station::frequency, &d, &SettingsDialog::showFrequency);
	connect(m_telemetry, &PanelSource::audioLevel, &d, [this, &d] { d.showLevel(m_panel->levelText()); });
	if (d.exec() == QDialog::Accepted && !guided)
		useSettings(d);              /* The guided setup has used them already. */
}

void MainWindow::useSettings(const SettingsDialog &d)
{
	m_settings = d.settings();
	m_settings.save();
	/* Another station may have called while the window was open. */
	m_applyLater = m_session != RadioPanel::Session::None;
	if (!m_applyLater)
		applySettings();
	if (!d.newPassword().isEmpty()) {
		m_station->setPassword(d.newPassword());
		reloadPat({});
	}
}

void MainWindow::applySettings()
{
	setWindowTitle(tr("Post73: %1").arg(m_settings.callsign));
	m_map->useSettings(m_settings);
	m_panel->setRadio(m_settings.modem == Settings::Modem::Ardop
				  ? m_settings.radioName()
				  : tr("%1, %2").arg(m_settings.modemName(), m_settings.radioName()));
	m_panel->setGateways(m_log, m_settings.modemKey());
	setModem(false, tr("Starting the modem"));
	QGuiApplication::setOverrideCursor(Qt::WaitCursor);
	m_station->start(m_settings);
	QGuiApplication::restoreOverrideCursor();
	loadFolders();              /* Another callsign has other mail. */
	refresh();
}

/* Pat reads its settings only when told to. It cannot be told while a session
 * is running, because that ends the session. */
void MainWindow::reloadPat(const std::function<void(bool)> &then)
{
	if (m_session != RadioPanel::Session::None || !m_settings.complete()) {
		m_reloadLater = m_session != RadioPanel::Session::None;
		if (then)
			then(false);
		return;
	}
	m_station->writePatConfig(m_settings);
	m_pat->reload([then](bool ok, const QByteArray &) {
		if (then)
			then(ok);
	});
}

void MainWindow::closeEvent(QCloseEvent *e)
{
	if (m_session != RadioPanel::Session::None
	    && QMessageBox::question(this, windowTitle(),
				     tr("A session with %1 is in progress. End it and exit?").arg(m_gateway.call))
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

/* --- mail ------------------------------------------------------------------ */

MainWindow::Folder MainWindow::folder() const { return Folder(qBound(0, m_folders->currentRow(), int(Own))); }

QString MainWindow::box() const { return folder() == Own ? m_folders->currentItem()->text() : box(folder()); }

QString MainWindow::boxDir(const QString &box) const
{
	return QStringLiteral("%1/%2/%3").arg(m_station->mailboxDir(), m_settings.callsign, box);
}

QString MainWindow::box(Folder f)
{
	switch (f) {
	case Inbox: return "in";
	case Outbox: return "out";
	case Sent: return "sent";
	case Archive: return "archive";
	case Deleted: return "deleted";
	default: return {};
	}
}

void MainWindow::refresh()
{
	loadFolder();
	updateCounts();
}

void MainWindow::loadFolder()
{
	const Folder f = folder();
	if (f == Drafts) {
		showList(drafts());
		return;
	}
	if (!m_pat->ready()) {
		showList({});
		return;
	}
	const QString b = box();
	if (f == Deleted || f == Own) {           /* Pat does not list these. */
		showList(MailFolders::read(boxDir(b)));
		return;
	}
	m_pat->list(b, [this, b](bool ok, QList<MailMessage> list) {
		if (b != box() || !ok)
			return;
		/* Pat's list leaves out the size, but its file on disk is the
		 * message as it goes over the air, before compression. */
		for (MailMessage &m : list) {
			const QFileInfo i(boxDir(b) + '/' + m.mid + ".b2f");
			if (i.exists())
				m.size = i.size();
		}
		showList(list);
	});
}

void MainWindow::showList(const QList<MailMessage> &list)
{
	const QString keep = m_keep;
	{
		const QSignalBlocker quiet(m_table->selectionModel());
		m_model->set(list, folder() == Outbox || folder() == Sent || folder() == Drafts,
			     m_settings.callsign);
	}
	const int row = m_model->find(keep);
	if (row >= 0) {
		const QSignalBlocker quiet(m_table->selectionModel());
		m_table->selectRow(m_filter->mapFromSource(m_model->index(row, 0)).row());
	}
	selectionChanged();
}

bool MainWindow::selected(MailMessage *m) const
{
	const QList<MailMessage> l = selection();
	if (l.size() != 1)
		return false;
	*m = l.first();
	return true;
}

QList<MailMessage> MainWindow::selection() const
{
	QList<MailMessage> l;
	for (const QModelIndex &i : m_table->selectionModel()->selectedRows())
		l << m_model->at(m_filter->mapToSource(i).row());
	return l;
}

void MainWindow::selectionChanged()
{
	MailMessage m;
	if (!selected(&m)) {
		m_keep.clear();
		clearReader();
		if (const auto n = selection().size(); n > 1)
			m_empty->setText(tr("%1 messages selected.").arg(n));
		updateActions();
		return;
	}
	const bool already = m_open.mid == m.mid && m_keep == m.mid;
	m_keep = m.mid;
	updateActions();
	if (already)
		return;
	const Folder f = folder();
	if (f == Drafts) {
		showMessage(m);
		return;
	}
	const QString b = box();
	m_pat->fetch(b, m.mid, [this, b, m](bool ok, const MailMessage &full) {
		if (b != box() || m_keep != m.mid)
			return;
		if (!ok) {
			clearReader();
			return;
		}
		showMessage(full);
		updateActions();
		if (m.unread) {
			m_pat->setRead(b, m.mid, true, [this](bool, const QByteArray &) { updateCounts(); });
			const int row = m_model->find(m.mid);
			if (row >= 0)
				m_model->markRead(row, true);
		}
	});
}

void MainWindow::showMessage(const MailMessage &m)
{
	m_open = m;
	m_subject->setText(m.subject.isEmpty() ? tr("(no subject)") : m.subject);
	const QString day = whenText(m.date, false), at = m.date.toString("HH:mm");
	QString meta = folder() == Drafts
		? tr("Draft to %1. Double-click the draft in the list to keep writing.")
			  .arg(m.to.isEmpty() ? tr("nobody yet") : m.to.join(", "))
		: tr("From %1 to %2, %3 at %4").arg(m.from, m.to.join(", "), day, at);
	if (!m.cc.isEmpty())
		meta += tr("\nCopy to %1").arg(m.cc.join(", "));
	m_meta->setText(meta);
	/* Plain text only: this came over the air from a stranger. */
	m_text->setPlainText(m.body);

	auto *row = static_cast<QHBoxLayout *>(m_files->layout());
	while (QLayoutItem *i = row->takeAt(0)) {
		if (i->widget())
			i->widget()->deleteLater();
		delete i;
	}
	for (const Attachment &a : m.files) {
		const bool form = isFormData(a.name);
		auto *b = new QPushButton(QIcon(form ? ":/icons/form.svg" : ":/icons/attach.svg"),
					  form ? tr("Show the form")
					       : QStringLiteral("%1 (%2)").arg(a.name, sizeText(a.size)));
		b->setToolTip(form ? tr("View the completed form in your web browser")
				   : tr("Save this attachment"));
		b->setEnabled(folder() != Drafts);
		connect(b, &QPushButton::clicked, this, [this, form, name = a.name] {
			if (form)
				viewForm(name);
			else
				saveAttachment(name);
		});
		row->addWidget(b);
	}
	row->addStretch();
	m_files->setVisible(!m.files.isEmpty());
	m_subject->show();
	m_meta->show();
	m_text->show();
	m_empty->hide();
}

void MainWindow::clearReader()
{
	m_open = {};
	m_subject->hide();
	m_meta->hide();
	m_text->clear();
	m_text->hide();
	m_files->hide();
	m_empty->show();
	if (!m_settings.complete())
		return;
	if (m_filter->rowCount() > 0)
		m_empty->setText(tr("Choose a message to read it here."));
	else if (!m_search->text().trimmed().isEmpty())
		m_empty->setText(tr("No messages in this folder match your search."));
	else if (folder() == Outbox)
		m_empty->setText(tr("Nothing is waiting to be sent."));
	else
		m_empty->setText(tr("This folder is empty."));
}

void MainWindow::updateActions()
{
	const Folder f = folder();
	MailMessage m;
	const bool one = selected(&m), loaded = one && m_open.mid == m.mid;
	const bool any = !selection().isEmpty(), kept = f != Outbox && f != Drafts;
	const bool mine = m_open.from.compare(m_settings.callsign, Qt::CaseInsensitive) == 0;
	m_reply->setEnabled(loaded && kept && f != Sent && !mine);
	m_replyAll->setEnabled(m_reply->isEnabled());
	m_forward->setEnabled(loaded && f != Drafts);
	m_asNew->setEnabled(m_forward->isEnabled());
	m_addSender->setEnabled(m_reply->isEnabled());
	m_saveAct->setEnabled(loaded);
	if (m_printAct)
		m_printAct->setEnabled(loaded);
	m_delete->setEnabled(any);
	/* Out of the outbox it would never be sent, without a word. */
	m_archive->setEnabled(any && kept && f != Archive);
	m_moveMenu->setEnabled(any && kept);
	m_unread->setEnabled(any && kept && f != Sent);
}

void MainWindow::updateCounts()
{
	auto set = [this](int f, int n) {
		m_folders->item(f)->setData(CountRole, n);
		m_folders->item(f)->setData(Qt::AccessibleTextRole,
			n ? tr("%1, %2").arg(m_folders->item(f)->text()).arg(n) : m_folders->item(f)->text());
	};
	set(Drafts, int(drafts().size()));
	if (!m_pat->ready())
		return;
	m_pat->list("in", [set](bool ok, const QList<MailMessage> &l) {
		if (ok)
			set(Inbox, int(std::count_if(l.begin(), l.end(), [](const MailMessage &m) { return m.unread; })));
	});
	m_pat->list("out", [this, set](bool ok, const QList<MailMessage> &l) {
		if (!ok)
			return;
		m_waiting = int(l.size());
		set(Outbox, m_waiting);
		updateSession();
	});
}

QList<MailMessage> MainWindow::drafts() const
{
	QList<MailMessage> l;
	for (const QJsonValue &v : Files::read(Files::path("drafts.json")).array())
		l << MailMessage::fromJson(v.toObject());
	return l;
}

void MainWindow::storeDrafts(const QList<MailMessage> &l)
{
	QJsonArray a;
	for (const MailMessage &m : l)
		a << m.toJson();
	if (!Files::write(Files::path("drafts.json"), QJsonDocument(a)))
		failed(tr("Couldn't save the draft."), {});
	refresh();
}

void MainWindow::compose(const MailMessage &m)
{
	if (!m_settings.complete())
		return;
	/* A draft that is already open comes to the front instead. */
	if (!m.mid.isEmpty())
		for (QWidget *w : QApplication::topLevelWidgets())
			if (auto *c = qobject_cast<ComposeWindow *>(w); c && c->draftId() == m.mid) {
				c->raise();
				c->activateWindow();
				return;
			}
	auto without = [this](const QString &id) {
		QList<MailMessage> l = drafts();
		l.erase(std::remove_if(l.begin(), l.end(), [&](const MailMessage &d) { return d.mid == id; }), l.end());
		return l;
	};
	auto *w = new ComposeWindow(m_pat, m);
	connect(w, &ComposeWindow::draftSaved, this, [this, without](MailMessage d) {
		d.from = m_settings.callsign;
		storeDrafts(without(d.mid) << d);
	});
	connect(w, &ComposeWindow::queued, this, [this, without](const QString &id) {
		if (id.isEmpty())
			refresh();
		else
			storeDrafts(without(id));
	});
	w->show();
}

void MainWindow::reply(bool all)
{
	MailMessage m;
	m.to = {m_open.from};
	if (all) {
		for (const QString &a : m_open.to + m_open.cc)
			if (a.compare(m_settings.callsign, Qt::CaseInsensitive) != 0 && !m.to.contains(a))
				m.cc << a;
	}
	m.subject = prefixed("Re:", m_open.subject);
	m.body = quoted(m_open);
	m.peerToPeer = m_open.peerToPeer;

	const auto form = std::find_if(m_open.files.cbegin(), m_open.files.cend(),
				       [](const Attachment &a) { return isFormData(a.name); });
	if (form == m_open.files.cend()) {
		compose(m);
		return;
	}
	replyToForm(m, form->name);
}

/* Some forms come with another for the answer, as ICS-213 does. */
static bool hasReplyForm(const QByteArray &form)
{
	QXmlStreamReader x(form);
	while (!x.atEnd())
		if (x.readNext() == QXmlStreamReader::StartElement && x.name() == u"reply_template"
		    && !x.readElementText(QXmlStreamReader::SkipChildElements).trimmed().isEmpty())
			return true;
	return false;
}

void MainWindow::replyToForm(const MailMessage &m, const QString &file)
{
	const QString b = box(), mid = m_open.mid;
	m_pat->fetchAttachment(b, mid, file, [this, m, b, mid, file](bool ok, const QByteArray &data) {
		if (!ok || !hasReplyForm(data)) {
			compose(m);
			return;
		}
		const QString key = FormWait::newKey();
		const QUrl url = m_pat->formReplyUrl(b, mid, file, key);
		QMessageBox ask(QMessageBox::Question, tr("Reply"),
				tr("This form has its own reply form."), QMessageBox::Cancel, this);
		auto *fill = ask.addButton(tr("Fill in the reply form"), QMessageBox::AcceptRole);
		auto *plain = ask.addButton(tr("Write a plain reply"), QMessageBox::ActionRole);
		ask.setDefaultButton(fill);
		ask.exec();
		if (ask.clickedButton() == plain)
			compose(m);
		if (ask.clickedButton() != fill)
			return;
		m_pat->check(url, [this, url, key, m](bool ok, const QByteArray &why) {
			if (ok)
				waitForForm(url, key, m);
			else
				failed(tr("Couldn't open the reply form. Choose File > New form to download the "
					  "latest forms."), why);
		});
	});
}

void MainWindow::forward()
{
	MailMessage m;
	m.subject = prefixed("Fw:", m_open.subject);
	m.body = quoted(m_open);
	composeWith(m);
}

/* To send it again, or as a pattern for the next one. */
void MainWindow::editAsNew()
{
	MailMessage m;
	m.to = m_open.to;
	m.cc = m_open.cc;
	m.subject = m_open.subject;
	m.body = m_open.body;
	m.peerToPeer = m_open.peerToPeer;
	composeWith(m);
}

/* Collects the open message's attachments, then opens the window once with all of them. */
void MainWindow::composeWith(const MailMessage &m)
{
	if (m_open.files.isEmpty()) {
		compose(m);
		return;
	}
	auto building = std::make_shared<MailMessage>(m);
	auto left = std::make_shared<int>(int(m_open.files.size()));
	for (const Attachment &a : m_open.files)
		m_pat->fetchAttachment(box(), m_open.mid, a.name,
			[this, building, left, a](bool ok, const QByteArray &data) {
				if (ok)
					building->files << Attachment {a.name, data.size(), data};
				else
					failed(tr("Couldn't read the attachment %1. Check the attachments before you send.").arg(a.name), data);
				if (--*left == 0)
					compose(*building);
			});
}

void MainWindow::forEach(const QList<MailMessage> &l, const QString &problem,
			 const std::function<void(const MailMessage &, PatClient::Reply)> &what)
{
	m_keep.clear();
	auto left = std::make_shared<int>(int(l.size()));
	auto error = std::make_shared<QByteArray>();
	for (const MailMessage &m : l)
		what(m, [this, left, error, problem](bool ok, const QByteArray &why) {
			if (!ok)
				*error = why.isEmpty() ? QByteArray("?") : why;
			if (--*left > 0)
				return;
			refresh();
			if (!error->isEmpty())
				failed(problem, *error);
		});
}

void MainWindow::removeSelected()
{
	const QList<MailMessage> l = selection();
	if (l.isEmpty())
		return;
	const Folder f = folder();
	if (f != Drafts && f != Deleted) {
		moveSelected("deleted");
		return;
	}
	const QString what = l.size() == 1 ? tr("Delete \u201c%1\u201d? This can't be undone.").arg(l.first().subject)
					   : tr("Delete %1 messages? This can't be undone.").arg(l.size());
	QMessageBox ask(QMessageBox::Question, tr("Delete message"), what, QMessageBox::Cancel, this);
	ask.setTextFormat(Qt::PlainText);
	QPushButton *yes = ask.addButton(tr("Delete"), QMessageBox::DestructiveRole);
	ask.setDefaultButton(QMessageBox::Cancel);
	ask.exec();
	if (ask.clickedButton() != yes)
		return;
	if (f == Drafts) {
		m_keep.clear();
		QList<MailMessage> d = drafts();
		for (const MailMessage &m : l)
			d.erase(std::remove_if(d.begin(), d.end(), [&](const MailMessage &x) { return x.mid == m.mid; }), d.end());
		storeDrafts(d);
		return;
	}
	forEach(l, tr("Couldn't delete one or more messages. Check the folder and try again."), [this](const MailMessage &m, const PatClient::Reply &done) {
		m_pat->remove(box(Deleted), m.mid, done);
	});
}

void MainWindow::moveSelected(const QString &to)
{
	const QString from = box();
	if (from.isEmpty() || from == to)
		return;
	QDir().mkpath(boxDir(to));               /* Pat makes only its own four. */
	forEach(selection(), tr("Couldn't move one or more messages. Check the folder and try again."),
		[this, from, to](const MailMessage &m, const PatClient::Reply &done) { m_pat->move(from, m.mid, to, done); });
}

void MainWindow::fillMoveMenu()
{
	m_moveMenu->clear();
	auto add = [this](const QString &name, const QString &to) {
		if (to == box())
			return;
		connect(m_moveMenu->addAction(QString(name).replace('&', "&&")), &QAction::triggered, this,
			[this, to] { moveSelected(to); });
	};
	add(tr("Inbox"), "in");
	add(tr("Archive"), "archive");
	for (const QString &name : MailFolders::own(boxDir({})))
		add(name, name);
	m_moveMenu->addSeparator();
	connect(m_moveMenu->addAction(tr("New folder\u2026")), &QAction::triggered, this, [this] {
		if (const QString name = newFolder(); !name.isEmpty())
			moveSelected(name);
	});
}

void MainWindow::markUnread()
{
	const QList<MailMessage> l = selection();
	const QString b = box();
	m_table->clearSelection();
	forEach(l, tr("Couldn't mark one or more messages as unread. Try again."),
		[this, b](const MailMessage &m, const PatClient::Reply &done) { m_pat->setRead(b, m.mid, false, done); });
}

/* --- folders --------------------------------------------------------------- */

void MainWindow::loadFolders()
{
	const QString now = folder() == Own ? box() : QString();
	const int row = m_folders->currentRow();
	{
		const QSignalBlocker quiet(m_folders);
		while (m_folders->count() > Own)
			delete m_folders->takeItem(Own);
		for (const QString &name : MailFolders::own(boxDir({}))) {
			m_folders->addItem(new QListWidgetItem(QIcon(":/icons/folder.svg"), name));
			m_folders->item(m_folders->count() - 1)->setToolTip(name);
			if (name == now)
				m_folders->setCurrentRow(m_folders->count() - 1);
		}
		if (now.isEmpty())
			m_folders->setCurrentRow(row);
	}
	if (!now.isEmpty() && box() != now)
		m_folders->setCurrentRow(Inbox);
}

void MainWindow::folderMenu(const QPoint &at)
{
	const int row = m_folders->row(m_folders->itemAt(at));
	if (row >= 0)
		m_folders->setCurrentRow(row);
	QMenu menu(this);
	connect(menu.addAction(tr("New folder\u2026")), &QAction::triggered, this, [this] { newFolder(); });
	if (row >= Own) {
		connect(menu.addAction(tr("Rename\u2026")), &QAction::triggered, this, &MainWindow::renameFolder);
		connect(menu.addAction(tr("Remove\u2026")), &QAction::triggered, this, &MainWindow::removeFolder);
	} else if (row == Deleted) {
		QAction *a = menu.addAction(tr("Empty this folder\u2026"));
		a->setEnabled(m_model->rowCount() > 0);
		connect(a, &QAction::triggered, this, &MainWindow::emptyDeleted);
	}
	menu.exec(m_folders->viewport()->mapToGlobal(at));
}

/* The name of the folder made, or nothing. */
QString MainWindow::newFolder()
{
	if (!m_settings.complete())
		return {};
	QString name;
	for (;;) {
		bool ok = false;
		name = QInputDialog::getText(this, tr("New folder"), tr("Name"), QLineEdit::Normal, name, &ok).trimmed();
		if (!ok)
			return {};
		const QString problem = MailFolders::problem(boxDir({}), name);
		if (problem.isEmpty())
			break;
		QMessageBox::information(this, tr("New folder"), problem);
	}
	if (!QDir().mkpath(boxDir(name))) {
		failed(tr("Couldn't create the folder. Try a different name."), {});
		return {};
	}
	loadFolders();
	return name;
}

void MainWindow::renameFolder()
{
	const QString old = box();
	bool ok = false;
	const QString name = QInputDialog::getText(this, tr("Rename folder"), tr("Name"), QLineEdit::Normal, old, &ok).trimmed();
	if (!ok || name == old)
		return;
	const QString problem = MailFolders::problem(boxDir({}), name);
	if (!problem.isEmpty() || !QDir().rename(boxDir(old), boxDir(name))) {
		failed(problem.isEmpty() ? tr("Couldn't rename the folder. Try a different name.") : problem, {});
		return;
	}
	m_folders->currentItem()->setText(name);
	loadFolders();
	refresh();
}

void MainWindow::removeFolder()
{
	const QString name = box();
	const int n = m_model->rowCount();
	const QString what = n == 0 ? tr("Remove the folder %1?").arg(name)
		: tr("Remove the folder %1? Post73 will move all its messages (%2) to Deleted.").arg(name).arg(n);
	if (QMessageBox::question(this, tr("Remove folder"), what, QMessageBox::Yes | QMessageBox::Cancel,
				  QMessageBox::Cancel) != QMessageBox::Yes)
		return;
	m_keep.clear();
	if (!MailFolders::dissolve(boxDir(name), boxDir(box(Deleted))))
		failed(tr("Couldn't finish removing the folder. Check which messages moved to Deleted."), {});
	loadFolders();
	refresh();
}

void MainWindow::emptyDeleted()
{
	QMessageBox ask(QMessageBox::Question, tr("Empty Deleted"),
			tr("Delete everything in this folder? This can't be undone."), QMessageBox::Cancel, this);
	QPushButton *yes = ask.addButton(tr("Delete"), QMessageBox::DestructiveRole);
	ask.setDefaultButton(QMessageBox::Cancel);
	ask.exec();
	if (ask.clickedButton() != yes)
		return;
	forEach(MailFolders::read(boxDir(box(Deleted))), tr("Couldn't delete one or more messages. Check the folder and try again."),
		[this](const MailMessage &m, const PatClient::Reply &done) { m_pat->remove(box(Deleted), m.mid, done); });
}

/* --- forms, requests and reports ------------------------------------------- */

void MainWindow::newForm()
{
	if (!m_pat->ready())
		return;
	FormsDialog d(m_pat, this);
	if (d.exec() != QDialog::Accepted)
		return;
	const QString key = FormWait::newKey();
	waitForForm(m_pat->formUrl(d.chosen(), key), key, {});
}

/* @p answered fills in what the form leaves open: whom a reply goes to. */
void MainWindow::waitForForm(const QUrl &url, const QString &key, const MailMessage &answered)
{
	auto *w = new FormWait(m_pat, url, key, this);
	connect(w, &FormWait::filled, this, [this, answered](MailMessage m) {
		if (m.to.isEmpty()) {
			m.to = answered.to;
			m.cc = answered.cc;
		}
		if (m.subject.isEmpty())
			m.subject = answered.subject;
		m.peerToPeer = answered.peerToPeer;
		compose(m);
	});
	w->show();
}

void MainWindow::viewForm(const QString &file)
{
	const QUrl url = m_pat->formViewUrl(box(), m_open.mid, file);
	/* A look first, because the browser would only show Pat's error. */
	m_pat->check(url, [this, url](bool ok, const QByteArray &why) {
		if (ok)
			QDesktopServices::openUrl(url);
		else
			failed(tr("Couldn't display the form. Choose File > New form to download the latest forms. "
				  "You can also read the answers in the message text."), why);
	});
}

void MainWindow::queued()
{
	refresh();
	statusBar()->showMessage(tr("Added to the outbox. Post73 will send it the next time you connect."), 6000);
}

void MainWindow::request()
{
	if (!m_pat->ready())
		return;
	RequestDialog d(m_settings, this);
	if (d.exec() != QDialog::Accepted)
		return;
	m_pat->post(d.message(), [this](bool ok, const QByteArray &why) {
		if (ok)
			queued();
		else
			failed(tr("Couldn't add the request to the outbox."), why);
	});
}

void MainWindow::sendPosition()
{
	if (!m_pat->ready())
		return;
	PositionDialog d(m_settings, this);
	if (d.exec() != QDialog::Accepted)
		return;
	m_pat->sendPosition(QDateTime::currentDateTimeUtc(), d.lat(), d.lon(), d.comment(), [this](bool ok, const QByteArray &why) {
		if (ok)
			queued();
		else
			failed(tr("Couldn't add the position report to the outbox."), why);
	});
}

void MainWindow::deletePosition()
{
	if (!m_pat->ready())
		return;
	QStringList sent;
	for (const QString &b : QStringList {"sent", "archive", "deleted"} + MailFolders::own(boxDir({})))
		sent << boxDir(b);
	DeletePositionDialog d(PositionReport::find(boxDir("out"), sent), this);
	if (d.exec() != QDialog::Accepted)
		return;
	const PositionReport p = d.chosen();
	if (p.state == PositionReport::Waiting) {
		m_pat->remove("out", p.mid, [this](bool ok, const QByteArray &why) {
			refresh();
			if (ok)
				statusBar()->showMessage(tr("Took the position report out of the outbox."), 6000);
			else
				failed(tr("Couldn't take the position report out of the outbox. "
					  "Post73 may have just sent it."), why);
		});
		return;
	}
	/* Winlink deletes the report that has this time. */
	m_pat->sendPosition(p.when, p.lat, p.lon, "DELETE", [this](bool ok, const QByteArray &why) {
		if (ok)
			queued();
		else
			failed(tr("Couldn't add the request to the outbox."), why);
	});
}

void MainWindow::messageLog()
{
	if (!m_settings.complete())
		return;
	QList<MailMessage> l;
	for (const QString &b : QStringList {"in", "sent", "archive"} + MailFolders::own(boxDir({})))
		l += MailFolders::read(boxDir(b));
	LogDialog(m_settings, l, this).exec();
}

void MainWindow::addSender()
{
	const QString a = m_open.from;
	if (AddressBook::knows(a)) {
		QMessageBox::information(this, tr("Address book"), tr("%1 is already in your address book.").arg(a));
		return;
	}
	bool ok = false;
	const QString name = QInputDialog::getText(this, tr("Address book"), tr("Name for %1").arg(a),
						   QLineEdit::Normal, {}, &ok).trimmed();
	if (ok)
		AddressBook::add(name, a);
}

void MainWindow::saveMessage()
{
	QString name = m_open.subject;
	static const QRegularExpression odd(R"([\\/:*?"<>|\x00-\x1f]+)");
	name = name.replace(odd, " ").simplified().left(60);
	const QString path = QFileDialog::getSaveFileName(
		this, tr("Save message"),
		QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + '/'
			+ (name.isEmpty() ? tr("Message") : name) + ".txt", tr("Text (*.txt)"));
	if (path.isEmpty())
		return;
	QString text = m_meta->text() + '\n' + tr("Subject: %1").arg(m_open.subject) + '\n';
	for (const Attachment &a : m_open.files)
		text += tr("Attachment: %1 (%2)").arg(a.name, sizeText(a.size)) + '\n';
	text += '\n' + m_open.body + '\n';
	QSaveFile f(path);
	if (!f.open(QIODevice::WriteOnly | QIODevice::Text) || f.write(text.toUtf8()) < 0 || !f.commit())
		failed(tr("Couldn't save the message. Try a different file name or folder."), f.errorString().toUtf8());
}

void MainWindow::printMessage()
{
#ifdef HAVE_PRINTING
	QPrinter printer(QPrinter::HighResolution);
	QPrintDialog d(&printer, this);
	if (d.exec() != QDialog::Accepted)
		return;
	QTextDocument doc;
	doc.setHtml(QStringLiteral("<h3>%1</h3><p>%2</p><pre style='white-space:pre-wrap'>%3</pre>")
			    .arg(m_open.subject.toHtmlEscaped(),
				 m_meta->text().toHtmlEscaped().replace('\n', "<br>"), m_open.body.toHtmlEscaped()));
	doc.print(&printer);
#endif
}

void MainWindow::saveAttachment(const QString &name)
{
	/* The name came with the message, so only its last part is offered. */
	const QString suggested = QFileInfo(QString(name).replace('\\', '/')).fileName();
	const QString path = QFileDialog::getSaveFileName(
		this, tr("Save attachment"),
		QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + '/' + suggested);
	if (path.isEmpty())
		return;
	m_pat->fetchAttachment(box(), m_open.mid, name, [this, path](bool ok, const QByteArray &data) {
		QFile f(path);
		if (!ok || !f.open(QIODevice::WriteOnly) || f.write(data) != data.size())
			failed(tr("Couldn't save the attachment. Try saving it again."), ok ? f.errorString().toUtf8() : data);
	});
}

void MainWindow::openAddressBook()
{
	AddressBook d(this);
	connect(&d, &AddressBook::writeTo, this, [this](const QString &a) {
		MailMessage m;
		if (!a.isEmpty())
			m.to = {a};
		compose(m);
	});
	d.exec();
}

void MainWindow::failed(const QString &what, const QByteArray &why)
{
	QMessageBox b(QMessageBox::Warning, windowTitle(), what, QMessageBox::Ok, this);
	b.setInformativeText(QString::fromUtf8(why));
	b.exec();
}

/* --- radio ----------------------------------------------------------------- */

bool MainWindow::canConnect() const { return m_modemUp && m_pat->ready(); }

void MainWindow::setModem(bool up, const QString &why)
{
	m_modemUp = up;
	if (std::exchange(m_modemWhy, why) != why && !why.isEmpty())
		m_station->note(why);
	m_dot->setPixmap([up] {
		QPixmap p(26, 18);
		p.fill(Qt::transparent);
		QPainter q(&p);
		q.setRenderHint(QPainter::Antialiasing);
		q.setPen(QPen(QColor(up ? "#2f8a57" : "#7d8a96"), 1.5));
		q.setBrush(up ? QBrush(QColor("#2f8a57")) : QBrush(Qt::NoBrush));
		q.drawEllipse(QRectF(12, 4.5, 9, 9));
		return p;
	}());
	QString radio = tr("Radio not connected");
	if (up)
		radio = tr("Radio connected");
	else if (m_station->radioUp())
		radio = tr("%1 not running").arg(m_settings.modemName());
	m_stRadio->setText(radio);
	m_stChannel->clear();
	QString message = tr("No signal display with %1").arg(m_settings.modemName());
	if (!up)
		message = why;
	else if (m_settings.modem == Settings::Modem::Ardop)
		message = tr("Waiting for receive audio");
	else if (m_station->mercuryWindow())
		message = tr("The waterfall is in Mercury's window");
	m_panel->waterfall()->setMessage(message);
	m_panel->clearLevel();
	updateSession();
}

void MainWindow::onLink(const LinkStatus &s)
{
	if (s.ptt)
		m_stChannel->setText(tr("Transmitting"));
	else
		m_stChannel->setText(s.busy ? tr("Channel busy") : tr("Channel clear"));
}

/* Named as in the protocol, which is what anyone reading this along with another
 * program's log needs. */
void MainWindow::onFrame(const FrameRecord &f)
{
	if (m_session == RadioPanel::Session::None && f.frameType >= ARDOP_FT_CON_REQ_MIN
	    && f.frameType <= ARDOP_FT_CON_REQ_MAX)
		m_signal.clear();          /* A new contact begins. */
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

void MainWindow::updateSignals()
{
	using S = RadioPanel::Session;
	const bool talking = !m_internet && (m_session == S::Connected || (m_session == S::Ending && m_answered));
	if (!talking && m_signal.old(QDateTime::currentDateTime()))
		m_panel->setSignals({}, {}, false);
	else
		m_panel->setSignals(m_signal.received(), m_signal.reported(), talking || !m_signal.reported().isEmpty());
}

void MainWindow::showResult(const QString &text, bool done)
{
	m_stripText->setText(text);
	m_stripClose->setVisible(done);
	if (m_strip->property("done").toBool() != done) {
		m_strip->setProperty("done", done);
		m_strip->style()->polish(m_strip);
	}
	m_strip->setVisible(!text.isEmpty());
}

void MainWindow::beginSession()
{
	m_progress.clear();
	m_lastLog.clear();
	m_farEnd.clear();
	m_sentTitle.clear();
	m_receivedTitle.clear();
	m_eventsAt = QFileInfo(Files::path("pat-events.json")).size();
	showResult({}, false);
}

/* What went each way in the session that just ended, by Pat's own record: one JSON
 * object a line, written before it says that the session is over. */
QString MainWindow::mailMoved() const
{
	qsizetype sent = 0, received = 0;
	QFile f(Files::path("pat-events.json"));
	if (f.open(QIODevice::ReadOnly) && f.seek(m_eventsAt <= f.size() ? m_eventsAt : 0))
		while (!f.atEnd()) {
			const QJsonObject o = QJsonDocument::fromJson(f.readLine()).object();
			if (o["what"].toString() != QLatin1String("exchange"))
				continue;
			sent += o["sent"].toArray().size();
			received += o["received"].toArray().size();
		}
	QString in = tr("No new messages.");
	if (received > 1)
		in = tr("%1 new messages arrived.").arg(received);
	else if (received == 1)
		in = m_receivedTitle.isEmpty() ? tr("1 new message arrived.")
					       : tr("\u201c%1\u201d arrived.").arg(m_receivedTitle);
	if (sent == 0)
		return in;
	QString out = tr("%1 messages were sent.").arg(sent);
	if (sent == 1)
		out = m_sentTitle.isEmpty() ? tr("1 message was sent.") : tr("\u201c%1\u201d was sent.").arg(m_sentTitle);
	return out + ' ' + in;
}

void MainWindow::showLog()
{
	m_live.show();
	m_live.setWindowState(m_live.windowState() & ~Qt::WindowMinimized);
	m_live.raise();
	m_live.activateWindow();
}

void MainWindow::updateSession()
{
	using S = RadioPanel::Session;
	m_panel->setSession(m_session, canConnect(), m_internet);
	const bool idle = m_session == S::None;
	enableActions();

	Words words;
	switch (m_session) {
	case S::None: words = idleWords(); break;
	case S::Calling: words = callingWords(); break;
	case S::Connected: words = connectedWords(); break;
	case S::Ending: words = endingWords(); break;
	}
	const QString &session = words.session;
	QString &note = words.note;
	m_panel->setActivity(words.card);
	m_stSession->setText(session);
	const QString tip = idle && !m_heard.isEmpty() ? addHeard(&note) : QString();
	m_panel->setNote(words.card.headline.isEmpty() ? note : QString(), tip);
	if (m_internet && !idle)
		showResult(note, false);
	updateSignals();
	if (std::exchange(m_lastState, session) != session)
		m_station->note(session);
	const QDateTime last = m_log.lastConnected();
	m_stLast->setText(last.isValid()
		? tr("Last connected %1 at %2").arg(whenText(last, false), last.toString("HH:mm"))
		: QString());
	updateMap(session);
}

void MainWindow::enableActions()
{
	const bool idle = m_session == RadioPanel::Session::None;
	if (m_finder)
		m_finder->setRadio(canConnect(), m_modemUp ? QString() : m_modemWhy + tr(". Post73 will keep trying."));
	m_connectAct->setEnabled(idle && canConnect());
	m_stopAct->setEnabled(!idle);
	m_internetAct->setEnabled(idle && m_pat->ready());
	m_findAct->setEnabled(idle && m_pat->ready());
	m_enterAct->setEnabled(idle);
	m_settingsAct->setEnabled(idle);
	m_guideAct->setEnabled(idle);
	m_answerAct->setEnabled(m_pat->ready() && (idle || m_incoming));
}

MainWindow::Words MainWindow::idleWords() const
{
	Words w;
	w.session = tr("Not in a session");
	if (m_waiting == 1)
		w.note = tr("1 message waiting to send");
	else if (m_waiting > 1)
		w.note = tr("%1 messages waiting to send").arg(m_waiting);
	if (m_station->answering()) {
		w.session = m_listening ? tr("Answering calls") : tr("Not answering calls yet");
		if (!m_lastCall.isEmpty())
			w.note = m_lastCall;
		else if (m_listening)
			w.note = tr("Answering calls to %1. Your radio will transmit when a station calls.")
					 .arg(m_settings.callsign);
		else
			w.note = tr("Getting ready to answer calls\u2026");
	}
	return w;
}

MainWindow::Words MainWindow::callingWords() const
{
	Words w;
	if (m_internet) {
		w.session = tr("Connecting to Winlink over the internet");
		w.note = w.session + tr("\u2026");
		return w;
	}
	w.session = tr("Calling %1").arg(m_gateway.call);
	w.note = m_promptId.isEmpty() ? tr("Calling %1\u2026").arg(m_gateway.call)
				    : tr("Waiting for a clear channel\u2026");
	if (m_trying && m_total > 1)
		w.session += tr(", %1 of %2").arg(m_called + (m_settle.isActive() ? 1 : 0)).arg(m_total);
	if (m_settle.isActive())
		w.note = tr("Tuning to %1\u2026").arg(m_gateway.label());
	else if (m_trying && m_promptId.isEmpty())
		w.note = tr("Calling %1\u2026").arg(m_gateway.label());
	w.card = activity(w.note);
	return w;
}

MainWindow::Words MainWindow::connectedWords() const
{
	Words w;
	if (m_internet) {
		w.session = tr("Connected to Winlink over the internet");
		w.note = m_progress.isEmpty() ? tr("Connected to Winlink. Checking for mail\u2026") : m_progress;
		return w;
	}
	w.session = (m_incoming ? tr("%1 called and is connected") : tr("Connected to %1")).arg(m_gateway.call);
	w.note = m_progress.isEmpty() ? w.session : m_progress;
	/* Not how many were tried: beside "Connected", that bar would look
	 * like the progress of the mail. */
	w.card.headline = w.session;
	w.card.detail = m_progress;
	if (m_progress.isEmpty() && m_gateway.dialKhz > 0)
		w.card.detail = m_gateway.label();
	w.card.connected = true;
	return w;
}

MainWindow::Words MainWindow::endingWords() const
{
	Words w;
	w.session = m_answered || m_internet ? tr("Ending the session") : tr("Stopping the call");
	w.note = w.session + tr("\u2026");
	if (!m_internet) {
		if (!m_answered)
			w.card = activity({});
		w.card.headline = w.note;
		w.card.connected = m_answered;
	}
	return w;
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

void MainWindow::showMap() { m_map->open(); }

void MainWindow::updateMap(const QString &session)
{
	using S = RadioPanel::Session;
	using P = MapWindow::Phase;
	if (m_session == S::None || m_internet) {        /* The internet has no place on it. */
		const bool say = m_session != S::None || m_station->answering();
		m_map->setSession(P::Idle, {}, say ? session : QString());
		return;
	}
	P phase = P::Calling;
	if (m_session == S::Connected || (m_session == S::Ending && m_answered))
		phase = P::Connected;
	else if (m_session == S::Ending)
		phase = P::Ending;
	else if (m_settle.isActive())
		phase = P::Next;
	else if (!m_promptId.isEmpty())
		phase = P::Waiting;
	QString text = session;
	if (phase == P::Waiting)
		text += tr(". Waiting for a clear channel\u2026");
	else if (m_session == S::Connected && !m_progress.isEmpty())
		text += ". " + m_progress;
	m_map->setSession(phase, m_gateway, text);
}

/* What the panel shows of a call: how far down the list it is, and who didn't answer. */
RadioPanel::Activity MainWindow::activity(const QString &detail) const
{
	using A = RadioPanel::Activity;
	A a;
	if (!m_trying || m_incoming || m_total < 2) {
		a.headline = tr("Calling %1").arg(m_gateway.call);
		a.detail = detail;
		return a;
	}
	a.headline = tr("Trying gateway %1 of %2").arg(m_tried.size() + 1).arg(m_total);
	a.detail = detail;
	QStringList silent, busy, all;
	for (const Tried &t : m_tried) {
		a.steps << A::Tried;
		QStringList &l = t.busy ? busy : silent;
		l.removeAll(t.gateway.call);          /* It may have been called on two frequencies. */
		l.prepend(t.gateway.call);            /* The latest first, as a long list is cut short. */
		all << (t.busy ? tr("%1: the channel stayed busy") : tr("%1: no answer")).arg(t.gateway.label());
	}
	a.steps << A::Now;
	a.steps.append(QList<A::Step>(m_queue.size(), A::Ahead));
	QStringList about;
	if (!m_answered && !m_stopped && !m_queue.isEmpty())
		about << tr("Next is %1.").arg(m_queue.first().call);
	if (!silent.isEmpty())
		about << tr("No answer from %1.").arg(silent.join(", "));
	if (!busy.isEmpty())
		about << tr("Skipped because the channel stayed busy: %1.").arg(busy.join(", "));
	a.footnote = about.join(' ');
	a.tip = all.join('\n');
	return a;
}

void MainWindow::findGateway()
{
	Gateway here;
	here.dialKhz = double(m_hz) / 1000;
	/* Not everyone's antenna can follow the radio to another band. */
	GatewayDialog d(m_pat, &m_log, m_settings, m_settings.anyBand ? QString() : here.band(), this);
	m_finder = &d;
	updateSession();
	connect(&d, &GatewayDialog::tryAgain, this, [this] {
		if (m_session == RadioPanel::Session::None)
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
	EnterGatewayDialog d(m_settings.modemKey(), m_hz, this);
	if (d.exec() != QDialog::Accepted)
		return;
	m_log.use(d.gateway());
	m_panel->setGateways(m_log, m_settings.modemKey());
}

void MainWindow::connectNow()
{
	if (m_session != RadioPanel::Session::None || !canConnect())
		return;
	if (!m_panel->currentGateway(&m_gateway)) {
		findGateway();
		return;
	}
	m_log.use(m_gateway);
	m_panel->setGateways(m_log, m_settings.modemKey());
	m_session = RadioPanel::Session::Calling;
	m_signal.clear();
	m_answered = false;
	m_stopped = false;
	m_internet = false;
	/* A station typed in by hand was called for itself, not for its mail. */
	m_trying = m_settings.tryNext && m_gateway.km >= 0;
	if (!m_trying) {
		call();
		return;
	}
	prepareToTry();
	tuneAndCall();
}

/* The same mail, straight from Winlink's servers. Needs no modem and no radio. */
void MainWindow::connectInternet()
{
	if (m_session != RadioPanel::Session::None || !m_pat->ready())
		return;
	m_gateway = Gateway();
	m_gateway.call = tr("Winlink");
	m_session = RadioPanel::Session::Calling;
	m_signal.clear();
	m_internet = true;
	m_answered = false;
	m_stopped = false;
	m_trying = false;
	m_busySkip = false;
	beginSession();
	updateSession();
	const quint64 run = ++m_run;
	/* The password here is the same for everyone. The account's own is asked
	 * for, and never sent as it is, once the session has started. */
	m_pat->connectTo(QStringLiteral("telnet://{mycall}:CMSTelnet@%1/wl2k").arg(m_settings.cms),
			 [this, run](bool ok, const QByteArray &why) {
				 if (run == m_run)
					 sessionOver(ok, why);
			 });
}

void MainWindow::call()
{
	beginSession();
	m_busySkip = false;
	m_called++;
	updateSession();
	const quint64 run = ++m_run;
	dial([this, run](bool ok, const QByteArray &why) {
		if (run == m_run)
			sessionOver(ok, why);
	});
}

/* Call m_gateway. Pat tunes the radio for ARDOP, and the app for other modems. */
void MainWindow::dial(const PatClient::Reply &done)
{
	const QString url = m_gateway.url(m_trying ? m_settings.tryCalls : 0);
	if (m_gateway.ardop() || m_gateway.dialKhz <= 0) {
		m_pat->connectTo(url, done);
		return;
	}
	const quint64 run = m_run;
	m_station->tune(quint64(std::llround(m_gateway.dialKhz * 1000)), [this, run, url, done](bool ok) {
		if (run != m_run)
			return;
		if (m_stopped)
			done(false, {});
		else if (!ok)
			done(false, tr("The radio didn't tune to %1.").arg(m_gateway.frequency()).toUtf8());
		else
			m_pat->connectTo(url, done);
	});
}

/* Gets the list ready while the first gateway is being called. */
void MainWindow::prepareToTry()
{
	m_queue.clear();
	m_tried.clear();
	m_called = 0;
	m_total = 0;
	m_busy = 0;
	m_closed = 0;
	m_homeHz = m_hz;
	const Gateway from = m_gateway;
	m_pat->gateways(m_gateway.modem, false, [this, from](bool ok, const QByteArray &list) {
		if (!ok || !m_trying || m_gateway.key() != from.key())
			return;
		m_queue = gatewaysToTry(Gateway::listFromPat(list, from.modem), from, m_settings, m_log,
					QDateTime::currentDateTime(), &m_closed);
		m_total = int(m_queue.size()) + 1;
		updateSession();
	});
}

/* After a call nobody answered. False when there is nobody left to call. */
bool MainWindow::tryNext(bool noAnswer)
{
	if (m_busySkip)
		m_busy++;
	else if (!noAnswer)
		return false;              /* Something is wrong here, not there. */
	/* The list can be long enough for one to have closed since. */
	while (!m_queue.isEmpty() && !m_queue.first().openAt(QDateTime::currentDateTime())) {
		m_queue.removeFirst();
		m_closed++;
		m_total--;
	}
	if (m_queue.isEmpty() || !canConnect())
		return false;
	m_tried << Tried {m_gateway, m_busySkip};
	m_gateway = m_queue.takeFirst();
	tuneAndCall();
	return true;
}

/* Pat tunes the radio too, but puts it back after every call. Tuning first
 * keeps the radio from going back and forth between bands. */
void MainWindow::tuneAndCall()
{
	if (!m_gateway.ardop()) {          /* dial() waits for the radio itself. */
		call();
		return;
	}
	if (m_gateway.dialKhz > 0)
		m_station->tune(quint64(std::llround(m_gateway.dialKhz * 1000)));
	m_settle.start();
	updateSession();
}

void MainWindow::endTrying()
{
	m_settle.stop();
	m_busyWait.stop();
	m_queue.clear();
	if (m_trying && m_homeHz)
		m_station->tune(m_homeHz);
	m_trying = false;
}

void MainWindow::stopSession()
{
	if (m_session == RadioPanel::Session::None)
		return;
	const bool again = m_session == RadioPanel::Session::Ending;
	m_stopped = true;
	if (m_settle.isActive()) {         /* Between two calls, so nothing to stop. */
		sessionOver(false, {});
		return;
	}
	if (!m_promptId.isEmpty())
		m_pat->answerPrompt(m_promptId, "abort");
	else
		m_pat->disconnectNow(!m_internet && (again || !m_answered));   /* Nobody to say goodbye to before an answer. */
	m_session = RadioPanel::Session::Ending;
	updateSession();
}

void MainWindow::onStatus(bool connected, const QString &remote, bool listening)
{
	if (listening != m_listening) {
		m_listening = listening;
		updateSession();
	}
	if (m_incoming) {
		/* Its last log line, which says how it ended, comes a little later. */
		if (!connected)
			QTimer::singleShot(500, this, [this, run = m_run] {
				if (m_incoming && run == m_run)
					callOver();
			});
		return;
	}
	const QString from = remote.section(':', 1);
	const bool radio = !remote.startsWith("tcp:");
	if (connected && radio && m_station->answering()
	    && (m_session == RadioPanel::Session::None
		|| (m_session == RadioPanel::Session::Calling && !m_internet
		    && from.compare(m_gateway.call, Qt::CaseInsensitive) != 0))) {
		onCall(from);
		return;
	}
	if (m_internet && radio)
		return;
	if (!connected || m_answered || m_session == RadioPanel::Session::None)
		return;
	m_answered = true;
	if (m_internet)
		m_log.connectedNow();
	else
		m_log.record(m_gateway, true);
	if (m_trying) {
		m_log.use(m_gateway);
		m_panel->setGateways(m_log, m_settings.modemKey());
	}
	if (m_session == RadioPanel::Session::Calling)
		m_session = RadioPanel::Session::Connected;
	updateSession();
}

/* Pat reads whether to answer from its settings, so it has to be told to look. */
void MainWindow::setAnswering(bool on)
{
	m_station->setAnswering(on);
	m_lastCall.clear();
	reloadPat({});
	updateSession();
}

void MainWindow::onCall(const QString &from)
{
	/* Whatever was about to be called has to wait. The dial goes back to where
	 * it was when this is over. */
	m_run++;
	m_settle.stop();
	m_busyWait.stop();
	m_queue.clear();
	if (!m_promptId.isEmpty())
		m_pat->answerPrompt(std::exchange(m_promptId, QString()), "abort");
	if (m_prompt)
		m_prompt->reject();

	m_gateway = Gateway();
	m_gateway.call = from;
	m_incoming = true;
	m_answered = true;
	m_stopped = false;
	m_internet = false;
	m_received = 0;
	m_calledAt = QTime::currentTime().toString("HH:mm");
	beginSession();
	m_lastCall.clear();
	m_log.connectedNow();
	m_session = RadioPanel::Session::Connected;
	QApplication::alert(this);
	updateSession();
}

/* Nobody may be watching, so this says how it went in the panel and not in a
 * window. */
void MainWindow::callOver()
{
	const bool cut = !m_stopped && !m_lastLog.contains("Disconnected.");
	QString mail = tr("%1 new messages.").arg(m_received);
	if (m_received == 0)
		mail = tr("No new messages.");
	else if (m_received == 1)
		mail = tr("1 new message.");
	m_lastCall = tr("%1 called at %2.").arg(m_gateway.call, m_calledAt)
		     + ' ' + mail + (cut ? ' ' + tr("The connection dropped before the session ended.") : QString());
	m_incoming = false;
	m_map->finished(m_gateway, MapWindow::Result::Connected);
	m_station->sessionEnded();       /* Before it is tuned back. */
	m_heard.clear();                 /* The call was heard too, and is in the line above. */
	endTrying();
	afterSession();
}

void MainWindow::afterSession()
{
	m_session = RadioPanel::Session::None;
	m_progress.clear();
	const bool reload = std::exchange(m_reloadLater, false);
	if (std::exchange(m_applyLater, false)) {
		/* This restarts the modem, which may still have its ID to send. */
		QTimer::singleShot(Station::kIdMs, this, [this] {
			if (m_session == RadioPanel::Session::None)
				applySettings();
			else
				m_applyLater = true;
		});
	} else if (reload) {
		reloadPat({});
	}
	refresh();
	updateSession();
}

/* How the call went. */
void MainWindow::showOnMap(bool noAnswer)
{
	using R = MapWindow::Result;
	R r = R::Failed;
	if (m_answered)
		r = R::Connected;
	else if (m_stopped)
		r = R::Stopped;
	else if (m_busySkip)
		r = R::Busy;
	else if (noAnswer)
		r = R::NoAnswer;
	m_map->finished(m_gateway, r);
}

void MainWindow::sessionOver(bool ok, const QByteArray &why)
{
	const bool stopped = m_stopped, answered = m_answered;
	const bool noAnswer = !answered && m_lastLog.contains("Unable to establish connection")
			      && !m_lastLog.contains("modem closed");
	if (noAnswer && !stopped && !m_busySkip && !m_internet)
		m_log.record(m_gateway, false);
	if (!m_internet)
		showOnMap(noAnswer);
	if (m_trying && !answered && !stopped && tryNext(noAnswer))
		return;
	const bool triedAll = m_trying && !answered && (noAnswer || m_busySkip) && canConnect();
	if (answered && !m_internet)
		m_station->sessionEnded();       /* Before it is tuned back. */
	const QString with = m_internet ? tr("Internet mail") : m_gateway.call;
	endTrying();
	afterSession();
	showResult({}, false);
	/* The modem itself may be gone. After a session, leave it alone until it has
	 * sent its closing station ID. */
	if (!ok && !stopped && !noAnswer && !m_internet)
		QTimer::singleShot(answered ? Station::kIdMs : 0, this, [this] {
			if (m_session == RadioPanel::Session::None)
				m_station->recheckModem();
		});
	if (ok) {
		const QString result = tr("%1, %2: %3").arg(with, QTime::currentTime().toString("HH:mm"), mailMoved());
		showResult(result, true);
		m_station->note(result);
	}
	if (!ok && !stopped)
		explainFailure(answered, noAnswer, triedAll, why);
}

void MainWindow::explainFailure(bool answered, bool noAnswer, bool triedAll, const QByteArray &why)
{
	/* Pat's reason, without the time in front of it. */
	QString reason = m_lastLog;
	reason.remove(QRegularExpression("^\\d{4}/\\d\\d/\\d\\d \\d\\d:\\d\\d:\\d\\d "));
	if (reason.isEmpty())
		reason = QString::fromUtf8(why);
	if (answered && !m_farEnd.isEmpty())
		reason = tr("The other end said: %1").arg(m_farEnd);
	else if (answered && reason.contains("connection lost"))
		reason = m_internet
			? tr("The connection was lost before the session finished. Check your internet connection and try again.")
			: tr("The radio link was lost before the session finished. This can happen when signals are weak "
			     "or fading. You can call again or try another gateway.");
	auto *b = new QMessageBox(QMessageBox::Information, windowTitle(), QString(), QMessageBox::Ok, this);
	b->setAttribute(Qt::WA_DeleteOnClose);
	if (triedAll) {
		QStringList about;
		if (m_busy)
			about << tr("Skipped because the channel stayed busy: %1.").arg(m_busy);
		if (m_closed)
			about << tr("Skipped because the gateways are off the air at this hour: %1.").arg(m_closed);
		about << tr("You can change which gateways Post73 tries in File > Settings.");
		b->setText(m_called == 1 ? tr("%1 didn't answer. There are no other gateways to try.").arg(m_gateway.call)
					 : tr("None of the %1 gateways answered.").arg(m_called));
		b->setInformativeText(about.join(' '));
	} else if (m_internet && !answered) {
		b->setText(tr("Couldn't reach Winlink over the internet."));
		b->setInformativeText(tr("Check your internet connection and try again.\n\n%1").arg(reason));
	} else if (noAnswer) {
		b->setText(tr("%1 didn't answer.").arg(m_gateway.call));
		b->setInformativeText(tr("It may be off the air, busy, or out of range on this band."));
	} else if (answered) {
		b->setText(tr("The session with %1 ended early.").arg(m_gateway.call));
		m_station->note(b->text() + ' ' + reason);
		openWithOutbox(b, reason);
		return;
	} else {
		b->setText(tr("Couldn't start the call to %1.").arg(m_gateway.call));
		b->setInformativeText(reason);
	}
	m_station->note(b->text() + ' ' + reason);
	b->open();
}

/* Says what is still waiting to be sent, once Pat has counted it. */
void MainWindow::openWithOutbox(QMessageBox *b, const QString &reason)
{
	m_pat->list("out", [box = QPointer<QMessageBox>(b), reason](bool ok, const QList<MailMessage> &l) {
		if (!box)
			return;
		QString mail = tr("%1 messages are still in the outbox. Post73 will send them the next time you connect.")
				       .arg(l.size());
		if (!ok)
			mail = tr("Any messages Post73 didn't finish sending are still in the outbox.");
		else if (l.isEmpty())
			mail = tr("Your outbox is empty, so you don't have any mail waiting to go out.");
		else if (l.size() == 1)
			mail = tr("1 message is still in the outbox. Post73 will send it the next time you connect.");
		box->setInformativeText(reason + "\n\n" + mail);
		box->open();
	});
}

/* A box to tick for each message. The answer is what tells Pat which ones were. */
std::function<QString()> MainWindow::addChoices(QVBoxLayout *l, const QJsonArray &options)
{
	QList<QCheckBox *> boxes;
	for (const QJsonValue &v : options) {
		QString label = v.toObject()["desc"].toString();
		/* A gateway names each message. A station called directly may not. */
		label.replace("Unkown sender", tr("Unknown sender"));
		label.replace("Unknown subject", tr("no subject"));
		auto *c = new QCheckBox(label.replace('&', "&&"));
		c->setProperty("mid", v.toObject()["value"].toString());
		c->setChecked(v.toObject()["checked"].toBool());
		boxes << c;
		l->addWidget(c);
	}
	return [boxes] {
		QStringList on;
		for (QCheckBox *c : boxes)
			if (c->isChecked())
				on << c->property("mid").toString();
		return on.join(',');
	};
}

/* Questions Pat asks in the middle of a session. Each stops waiting by itself,
 * and promptGone then closes the window. */
void MainWindow::onPrompt(const QJsonObject &p)
{
	const QString id = p["id"].toString(), kind = p["kind"].toString();
	m_promptId = id;
	if (kind == "busy-channel") {
		if (m_trying)
			m_busyWait.start();
		updateSession();      /* Shown in the panel; Stop answers it. */
		return;
	}

	auto *d = new QDialog(this);
	d->setAttribute(Qt::WA_DeleteOnClose);
	d->setWindowTitle(windowTitle());
	d->setMinimumWidth(480);
	auto *l = new QVBoxLayout(d);
	l->setContentsMargins(22, 18, 22, 18);
	l->setSpacing(12);
	auto *text = new QLabel;
	text->setWordWrap(true);
	text->setTextFormat(Qt::PlainText);
	l->addWidget(text);
	auto *buttons = new QDialogButtonBox;
	auto button = [&](const QString &t, QDialogButtonBox::ButtonRole r) { return buttons->addButton(t, r); };
	std::function<QString()> value = [] { return QString(); };

	if (kind == "password") {
		text->setText(tr("Winlink password for %1").arg(m_settings.callsign));
		auto *e = new QLineEdit;
		e->setEchoMode(QLineEdit::Password);
		l->addWidget(e);
		button(tr("Continue"), QDialogButtonBox::AcceptRole);
		button(tr("Cancel"), QDialogButtonBox::RejectRole);
		value = [e] { return e->text(); };
	} else if (kind == "multi-select") {
		text->setText(tr("These messages are waiting. Choose the ones to download now.") + ' '
			      + (m_incoming ? tr("The others stay with %1.").arg(m_gateway.call)
					    : tr("The others stay at the gateway.")));
		value = addChoices(l, p["options"].toArray());
		button(tr("Download"), QDialogButtonBox::AcceptRole);
		button(tr("Not now"), QDialogButtonBox::RejectRole);
	} else if (kind == "pre-account-activation") {
		text->setText(tr("Is %1 already registered with Winlink?\n\nPost73 couldn't check. If the callsign is "
				 "new, Winlink will create your account during the first session and send you a message "
				 "with your password. Keep that message. You can't sign back in without the password.")
				      .arg(m_settings.callsign));
		button(tr("Continue"), QDialogButtonBox::AcceptRole);
		button(tr("Cancel"), QDialogButtonBox::RejectRole);
		value = [] { return QStringLiteral("confirmed"); };
	} else if (kind == "account-activation") {
		text->setText(tr("Winlink is ready to send your new account password. It only sends it "
				 "once, so write it down. Download it now?"));
		button(tr("Download"), QDialogButtonBox::AcceptRole);
		button(tr("Not now"), QDialogButtonBox::RejectRole);
		value = [] { return QStringLiteral("accept"); };
	} else {
		text->setText(p["message"].toString());
		button(tr("OK"), QDialogButtonBox::AcceptRole);
	}
	l->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, d, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
	connect(d, &QDialog::finished, this, [this, id, value](int r) {
		if (id != m_promptId)
			return;        /* It stopped waiting first. */
		m_promptId.clear();
		if (r != QDialog::Accepted && !m_answered)
			m_stopped = true;        /* Cancelled by choice, not a failure to report. */
		m_pat->answerPrompt(id, r == QDialog::Accepted ? value() : QString());
	});
	m_prompt = d;
	d->open();
}
