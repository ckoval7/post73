/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "livelog.h"

#include <QClipboard>
#include <QFileDialog>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollBar>
#include <QSettings>
#include <QShortcut>
#include <QStandardPaths>
#include <QTextBlock>
#include <QVBoxLayout>

#include "appversion.h"
#include "settings.h"

namespace {
constexpr int kMost = 10000;      /* Lines; several hours of traffic. */
}

LiveLog::LiveLog()
{
	setWindowTitle(tr("Live log"));
	setAttribute(Qt::WA_QuitOnClose, false);     /* It is not the main window. */
	resize(900, 480);

	m_view = new QPlainTextEdit;
	m_view->setReadOnly(true);
	m_view->setLineWrapMode(QPlainTextEdit::NoWrap);
	m_view->setMaximumBlockCount(kMost);
	m_view->setUndoRedoEnabled(false);
	m_view->setAccessibleName(tr("Log lines"));
	m_view->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
	QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	/* A style sheet sets the font of everything else. Consolas is on every Windows. */
	m_view->setStyleSheet(QStringLiteral("QPlainTextEdit { font-family: Consolas, \"%1\", monospace; font-size: 13px; }")
				      .arg(fixed.family()));

	auto source = [this](const QString &name, const QString &tip) {
		auto *c = new QCheckBox(name);
		c->setChecked(true);
		c->setToolTip(tip);
		connect(c, &QCheckBox::toggled, this, &LiveLog::rebuild);
		return c;
	};
	m_modem = source(tr("&Modem"), tr("Radio control and activity on the air"));
	m_pat = source(tr("&Pat"), tr("Mail transfers through Pat"));
	m_app = source(tr("&App"), tr("Post73 activity"));
	m_find = new QLineEdit;
	m_find->setPlaceholderText(tr("Show only lines containing"));
	m_find->setClearButtonEnabled(true);
	m_find->setMaximumWidth(280);
	connect(m_find, &QLineEdit::textChanged, this, &LiveLog::rebuild);
	auto *top = new QHBoxLayout;
	top->setSpacing(16);
	top->addWidget(new QLabel(tr("Show")));
	top->addWidget(m_modem);
	top->addWidget(m_pat);
	top->addWidget(m_app);
	top->addStretch();
	top->addWidget(m_find, 1);

	m_follow = new QCheckBox(tr("&Follow new lines"));
	m_follow->setChecked(true);
	m_follow->setToolTip(tr("Scroll up to stop following, or down to the end to follow again"));
	connect(m_follow, &QCheckBox::clicked, this, [this](bool on) {
		if (on)
			m_view->verticalScrollBar()->setValue(m_view->verticalScrollBar()->maximum());
	});
	/* By hand only: new lines move the end, not the position. */
	connect(m_view->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int v) {
		m_follow->setChecked(v >= m_view->verticalScrollBar()->maximum());
	});
	auto *note = new QLabel(tr("The log shows callsigns and message subjects. It never shows your password."));
	note->setProperty("role", "caption");
	auto button = [this](const QString &text, auto what) {
		auto *b = new QPushButton(text);
		connect(b, &QPushButton::clicked, this, what);
		return b;
	};
	auto *bottom = new QHBoxLayout;
	bottom->setSpacing(12);
	bottom->addWidget(m_follow);
	bottom->addWidget(note, 1);
	bottom->addWidget(button(tr("C&lear"), [this] {
		m_lines.clear();
		m_view->clear();
	}));
	bottom->addWidget(button(tr("&Copy"), [this] { QGuiApplication::clipboard()->setText(text()); }));
	bottom->addWidget(button(tr("&Save\u2026"), [this] { save(); }));

	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(12, 12, 12, 12);
	all->setSpacing(10);
	all->addLayout(top);
	all->addWidget(m_view, 1);
	all->addLayout(bottom);

	connect(new QShortcut(QKeySequence(Qt::Key_Escape), this), &QShortcut::activated, this, &QWidget::close);
	restoreGeometry(QSettings(Files::path("window.ini"), QSettings::IniFormat).value("log").toByteArray());
}

void LiveLog::open()
{
	show();
	setWindowState(windowState() & ~Qt::WindowMinimized);
	raise();
	activateWindow();
}

void LiveLog::add(const QString &source, const QString &text)
{
	const Line l {QDateTime::currentDateTime(), source, text};
	m_lines << l;
	if (m_lines.size() > kMost + kMost / 10)
		m_lines.remove(0, m_lines.size() - kMost);
	if (isVisible() && shown(l))
		append(l);
}

bool LiveLog::shown(const Line &l) const
{
	const QCheckBox *c = m_modem;   /* Mercury is a modem as well. */
	if (l.source == QLatin1String("Pat"))
		c = m_pat;
	else if (l.source == QLatin1String("App"))
		c = m_app;
	return c->isChecked() && (m_find->text().isEmpty() || plain(l).contains(m_find->text(), Qt::CaseInsensitive));
}

QString LiveLog::plain(const Line &l)
{
	return l.at.toString("HH:mm:ss  ") + l.source.leftJustified(8) + l.text;
}

void LiveLog::append(const Line &l)
{
	QScrollBar *bar = m_view->verticalScrollBar();
	const bool follow = m_follow->isChecked();
	const int was = bar->value();
	QTextCharFormat dim, name, body;
	dim.setForeground(QColor("#5d6975"));
	const char *color = "#7a4a00";
	if (l.source == QLatin1String("Pat"))
		color = "#1f6b41";
	else if (l.source == QLatin1String("App"))
		color = "#1b5a9e";
	name.setForeground(QColor(color));
	body.setForeground(QColor("#1d2329"));
	QTextCursor c(m_view->document());
	c.movePosition(QTextCursor::End);
	c.beginEditBlock();
	if (!m_view->document()->isEmpty())
		c.insertBlock();
	c.insertText(l.at.toString("HH:mm:ss  "), dim);
	c.insertText(l.source.leftJustified(8), name);
	c.insertText(l.text, body);
	c.endEditBlock();
	bar->setValue(follow ? bar->maximum() : was);
	m_follow->setChecked(follow);
}

void LiveLog::rebuild()
{
	if (!isVisible())
		return;
	m_view->setUpdatesEnabled(false);
	m_view->clear();
	m_follow->setChecked(true);
	for (const Line &l : std::as_const(m_lines))
		if (shown(l))
			append(l);
	m_view->setUpdatesEnabled(true);
}

QString LiveLog::text() const
{
	/* Whoever helps wants to know this first. */
	QString s = QStringLiteral("Version %1, %2, %3\n\n")
			    .arg(AppVersion::own().name,
				 QSysInfo::prettyProductName(), QDateTime::currentDateTime().toString(Qt::ISODate));
	for (const Line &l : m_lines)
		if (shown(l))
			s += plain(l) + '\n';
	return s;
}

void LiveLog::save()
{
	const QString path = QFileDialog::getSaveFileName(
		this, tr("Save log"),
		QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
			+ QDateTime::currentDateTime().toString("'/log 'yyyy-MM-dd HHmm'.txt'"),
		tr("Text (*.txt)"));
	if (path.isEmpty())
		return;
	QSaveFile f(path);
	if (!f.open(QIODevice::WriteOnly | QIODevice::Text) || f.write(text().toUtf8()) < 0 || !f.commit())
		QMessageBox::warning(this, windowTitle(), tr("Couldn't save the log. Try another folder. %1").arg(f.errorString()));
}

void LiveLog::showEvent(QShowEvent *e)
{
	QWidget::showEvent(e);
	if (!e->spontaneous())
		rebuild();
}

void LiveLog::hideEvent(QHideEvent *e)
{
	if (!e->spontaneous())
		QSettings(Files::path("window.ini"), QSettings::IniFormat).setValue("log", saveGeometry());
	QWidget::hideEvent(e);
}
