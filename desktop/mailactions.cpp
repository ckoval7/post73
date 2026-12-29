/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "mailactions.h"

#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#ifdef HAVE_PRINTING
#include <QPrintDialog>
#include <QPrinter>
#include <QTextDocument>
#endif
#include <algorithm>
#include <memory>

#include "addressbook.h"
#include "composewindow.h"
#include "formsdialog.h"
#include "grib.h"
#include "logdialog.h"
#include "mailfolders.h"
#include "problem.h"
#include "weatherwindow.h"

namespace {
QString quoted(const MailMessage &m)
{
	QString out = QCoreApplication::translate("MailActions", "\n\nOn %1, %2 wrote:\n")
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

MailActions::MailActions(const Settings &s, PatClient *pat, MailView *view, MailForms *forms, QWidget *window)
	: QObject(window), m_settings(s), m_pat(pat), m_view(view), m_forms(forms), m_window(window)
{
	connect(m_forms, &MailForms::write, this, &MailActions::compose);
	connect(m_view, &MailView::draftOpened, this, &MailActions::compose);
	connect(m_view->reader(), &MailReader::formOpened, m_forms, &MailForms::view);
	connect(m_view->reader(), &MailReader::attachmentOpened, this, &MailActions::saveAttachment);
	connect(m_view->reader(), &MailReader::weatherOpened, this, &MailActions::showWeather);
	connect(m_view, &MailView::folderMenu, this, &MailActions::folderMenu);
}

void MailActions::failed(const QString &what, const QByteArray &why) { showProblem(m_window, what, why); }

void MailActions::storeDrafts(const QList<MailMessage> &l)
{
	if (!MailFolders::storeDrafts(l))
		failed(tr("Couldn't save the draft."));
	m_view->refresh();
}

void MailActions::compose(const MailMessage &m)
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
	auto without = [](const QString &id) {
		QList<MailMessage> l = MailFolders::drafts();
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
			m_view->refresh();
		else
			storeDrafts(without(id));
	});
	w->show();
}

void MailActions::reply(bool all)
{
	MailMessage m;
	m.to = {m_view->reader()->open().from};
	if (all) {
		for (const QString &a : m_view->reader()->open().to + m_view->reader()->open().cc)
			if (a.compare(m_settings.callsign, Qt::CaseInsensitive) != 0 && !m.to.contains(a))
				m.cc << a;
	}
	m.subject = prefixed("Re:", m_view->reader()->open().subject);
	m.body = quoted(m_view->reader()->open());
	m.peerToPeer = m_view->reader()->open().peerToPeer;

	const auto form = std::find_if(m_view->reader()->open().files.cbegin(), m_view->reader()->open().files.cend(),
				       [](const Attachment &a) { return isFormData(a.name); });
	if (form == m_view->reader()->open().files.cend()) {
		compose(m);
		return;
	}
	m_forms->reply(m, form->name);
}

void MailActions::forward()
{
	MailMessage m;
	m.subject = prefixed("Fw:", m_view->reader()->open().subject);
	m.body = quoted(m_view->reader()->open());
	composeWith(m);
}

/* To send it again, or as a pattern for the next one. */
void MailActions::editAsNew()
{
	MailMessage m;
	m.to = m_view->reader()->open().to;
	m.cc = m_view->reader()->open().cc;
	m.subject = m_view->reader()->open().subject;
	m.body = m_view->reader()->open().body;
	m.peerToPeer = m_view->reader()->open().peerToPeer;
	composeWith(m);
}

/* Collects the open message's attachments, then opens the window once with all of them. */
void MailActions::composeWith(const MailMessage &m)
{
	if (m_view->reader()->open().files.isEmpty()) {
		compose(m);
		return;
	}
	auto building = std::make_shared<MailMessage>(m);
	auto left = std::make_shared<int>(int(m_view->reader()->open().files.size()));
	for (const Attachment &a : m_view->reader()->open().files)
		m_pat->fetchAttachment(m_view->box(), m_view->reader()->open().mid, a.name,
			[this, building, left, a](bool ok, const QByteArray &data) {
				if (ok)
					building->files << Attachment {a.name, data.size(), data};
				else
					failed(tr("Couldn't read the attachment %1. Check the attachments before you send.").arg(a.name), data);
				if (--*left == 0)
					compose(*building);
			});
}

template <typename What>
void MailActions::forEach(const QList<MailMessage> &l, const QString &problem, What what)
{
	m_view->forget();
	auto left = std::make_shared<int>(int(l.size()));
	auto error = std::make_shared<QByteArray>();
	for (const MailMessage &m : l)
		what(m, [this, left, error, problem](bool ok, const QByteArray &why) {
			if (!ok)
				*error = why.isEmpty() ? QByteArray("?") : why;
			if (--*left > 0)
				return;
			m_view->refresh();
			if (!error->isEmpty())
				failed(problem, *error);
		});
}

void MailActions::removeSelected()
{
	const QList<MailMessage> l = m_view->selection();
	if (l.isEmpty())
		return;
	const MailView::Folder f = m_view->folder();
	if (f != MailView::Drafts && f != MailView::Deleted) {
		moveSelected("deleted");
		return;
	}
	const QString what = l.size() == 1 ? tr("Delete \u201c%1\u201d? This can't be undone.").arg(l.first().subject)
					   : tr("Delete %1 messages? This can't be undone.").arg(l.size());
	QMessageBox ask(QMessageBox::Question, tr("Delete message"), what, QMessageBox::Cancel, m_window);
	ask.setTextFormat(Qt::PlainText);
	QPushButton *yes = ask.addButton(tr("Delete"), QMessageBox::DestructiveRole);
	ask.setDefaultButton(QMessageBox::Cancel);
	ask.exec();
	if (ask.clickedButton() != yes)
		return;
	if (f == MailView::Drafts) {
		m_view->forget();
		QList<MailMessage> d = MailFolders::drafts();
		for (const MailMessage &m : l)
			d.erase(std::remove_if(d.begin(), d.end(), [&](const MailMessage &x) { return x.mid == m.mid; }), d.end());
		storeDrafts(d);
		return;
	}
	forEach(l, tr("Couldn't delete one or more messages. Check the folder and try again."), [this](const MailMessage &m, const PatClient::Reply &done) {
		m_pat->remove("deleted", m.mid, done);
	});
}

void MailActions::moveSelected(const QString &to)
{
	const QString from = m_view->box();
	if (from.isEmpty() || from == to)
		return;
	QDir().mkpath(m_view->boxDir(to));               /* Pat makes only its own four. */
	forEach(m_view->selection(), tr("Couldn't move one or more messages. Check the folder and try again."),
		[this, from, to](const MailMessage &m, const PatClient::Reply &done) { m_pat->move(from, m.mid, to, done); });
}

void MailActions::fillMoveMenu(QMenu *menu)
{
	menu->clear();
	auto add = [this, menu](const QString &name, const QString &to) {
		if (to == m_view->box())
			return;
		connect(menu->addAction(QString(name).replace('&', "&&")), &QAction::triggered, this,
			[this, to] { moveSelected(to); });
	};
	add(tr("Inbox"), "in");
	add(tr("Archive"), "archive");
	for (const QString &name : MailFolders::own(m_view->boxDir({})))
		add(name, name);
	menu->addSeparator();
	connect(menu->addAction(tr("New folder\u2026")), &QAction::triggered, this, [this] {
		if (const QString name = newFolder(); !name.isEmpty())
			moveSelected(name);
	});
}

void MailActions::markUnread()
{
	const QList<MailMessage> l = m_view->selection();
	const QString b = m_view->box();
	m_view->clearSelection();
	forEach(l, tr("Couldn't mark one or more messages as unread. Try again."),
		[this, b](const MailMessage &m, const PatClient::Reply &done) { m_pat->setRead(b, m.mid, false, done); });
}

void MailActions::folderMenu(int row, const QPoint &at)
{
	if (row >= 0)
		m_view->showFolder(row);
	QMenu menu(m_window);
	connect(menu.addAction(tr("New folder\u2026")), &QAction::triggered, this, [this] { newFolder(); });
	if (row >= MailView::Own) {
		connect(menu.addAction(tr("Rename\u2026")), &QAction::triggered, this, &MailActions::renameFolder);
		connect(menu.addAction(tr("Remove\u2026")), &QAction::triggered, this, &MailActions::removeFolder);
	} else if (row == MailView::Deleted) {
		QAction *a = menu.addAction(tr("Empty this folder\u2026"));
		a->setEnabled(m_view->count() > 0);
		connect(a, &QAction::triggered, this, &MailActions::emptyDeleted);
	}
	menu.exec(at);
}

/* The name of the folder made, or nothing. */
QString MailActions::newFolder()
{
	if (!m_settings.complete())
		return {};
	QString name;
	for (;;) {
		bool ok = false;
		name = QInputDialog::getText(m_window, tr("New folder"), tr("Name"), QLineEdit::Normal, name, &ok).trimmed();
		if (!ok)
			return {};
		const QString problem = MailFolders::problem(m_view->boxDir({}), name);
		if (problem.isEmpty())
			break;
		QMessageBox::information(m_window, tr("New folder"), problem);
	}
	if (!QDir().mkpath(m_view->boxDir(name))) {
		failed(tr("Couldn't create the folder. Try a different name."));
		return {};
	}
	m_view->loadFolders();
	return name;
}

void MailActions::renameFolder()
{
	const QString old = m_view->box();
	bool ok = false;
	const QString name = QInputDialog::getText(m_window, tr("Rename folder"), tr("Name"), QLineEdit::Normal, old, &ok).trimmed();
	if (!ok || name == old)
		return;
	const QString problem = MailFolders::problem(m_view->boxDir({}), name);
	if (!problem.isEmpty() || !QDir().rename(m_view->boxDir(old), m_view->boxDir(name))) {
		failed(problem.isEmpty() ? tr("Couldn't rename the folder. Try a different name.") : problem);
		return;
	}
	m_view->renamed(name);
	m_view->loadFolders();
	m_view->refresh();
}

void MailActions::removeFolder()
{
	const QString name = m_view->box();
	const int n = m_view->count();
	const QString what = n == 0 ? tr("Remove the folder %1?").arg(name)
		: tr("Remove the folder %1? Post73 will move all its messages (%2) to Deleted.").arg(name).arg(n);
	if (QMessageBox::question(m_window, tr("Remove folder"), what, QMessageBox::Yes | QMessageBox::Cancel,
				  QMessageBox::Cancel) != QMessageBox::Yes)
		return;
	m_view->forget();
	if (!MailFolders::dissolve(m_view->boxDir(name), m_view->boxDir("deleted")))
		failed(tr("Couldn't finish removing the folder. Check which messages moved to Deleted."));
	m_view->loadFolders();
	m_view->refresh();
}

void MailActions::emptyDeleted()
{
	QMessageBox ask(QMessageBox::Question, tr("Empty Deleted"),
			tr("Delete everything in this folder? This can't be undone."), QMessageBox::Cancel, m_window);
	QPushButton *yes = ask.addButton(tr("Delete"), QMessageBox::DestructiveRole);
	ask.setDefaultButton(QMessageBox::Cancel);
	ask.exec();
	if (ask.clickedButton() != yes)
		return;
	forEach(MailFolders::read(m_view->boxDir("deleted")), tr("Couldn't delete one or more messages. Check the folder and try again."),
		[this](const MailMessage &m, const PatClient::Reply &done) { m_pat->remove("deleted", m.mid, done); });
}

void MailActions::messageLog()
{
	if (!m_settings.complete())
		return;
	QList<MailMessage> l;
	for (const QString &b : QStringList {"in", "sent", "archive"} + MailFolders::own(m_view->boxDir({})))
		l += MailFolders::read(m_view->boxDir(b));
	LogDialog(m_settings, l, m_window).exec();
}

void MailActions::addSender()
{
	const QString a = m_view->reader()->open().from;
	if (AddressBook::knows(a)) {
		QMessageBox::information(m_window, tr("Address book"), tr("%1 is already in your address book.").arg(a));
		return;
	}
	bool ok = false;
	const QString name = QInputDialog::getText(m_window, tr("Address book"), tr("Name for %1").arg(a),
						   QLineEdit::Normal, {}, &ok).trimmed();
	if (ok)
		AddressBook::add(name, a);
}

void MailActions::saveMessage()
{
	QString name = m_view->reader()->open().subject;
	static const QRegularExpression odd(R"([\\/:*?"<>|\x00-\x1f]+)");
	name = name.replace(odd, " ").simplified().left(60);
	const QString path = QFileDialog::getSaveFileName(
		m_window, tr("Save message"),
		QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + '/'
			+ (name.isEmpty() ? tr("Message") : name) + ".txt", tr("Text (*.txt)"));
	if (path.isEmpty())
		return;
	QString text = m_view->reader()->heading() + '\n' + tr("Subject: %1").arg(m_view->reader()->open().subject) + '\n';
	for (const Attachment &a : m_view->reader()->open().files)
		text += tr("Attachment: %1 (%2)").arg(a.name, sizeText(a.size)) + '\n';
	text += '\n' + m_view->reader()->open().body + '\n';
	QSaveFile f(path);
	if (!f.open(QIODevice::WriteOnly | QIODevice::Text) || f.write(text.toUtf8()) < 0 || !f.commit())
		failed(tr("Couldn't save the message. Try a different file name or folder."), f.errorString().toUtf8());
}

void MailActions::printMessage()
{
#ifdef HAVE_PRINTING
	QPrinter printer(QPrinter::HighResolution);
	QPrintDialog d(&printer, m_window);
	if (d.exec() != QDialog::Accepted)
		return;
	QTextDocument doc;
	doc.setHtml(QStringLiteral("<h3>%1</h3><p>%2</p><pre style='white-space:pre-wrap'>%3</pre>")
			    .arg(m_view->reader()->open().subject.toHtmlEscaped(),
				 m_view->reader()->heading().toHtmlEscaped().replace('\n', "<br>"), m_view->reader()->open().body.toHtmlEscaped()));
	doc.print(&printer);
#endif
}

void MailActions::saveAttachment(const QString &name)
{
	/* The name came with the message, so only its last part is offered. */
	const QString suggested = QFileInfo(QString(name).replace('\\', '/')).fileName();
	const QString path = QFileDialog::getSaveFileName(
		m_window, tr("Save attachment"),
		QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + '/' + suggested);
	if (path.isEmpty())
		return;
	m_pat->fetchAttachment(m_view->box(), m_view->reader()->open().mid, name, [this, path](bool ok, const QByteArray &data) {
		QFile f(path);
		if (!ok || !f.open(QIODevice::WriteOnly) || f.write(data) != data.size())
			failed(tr("Couldn't save the attachment. Try saving it again."), ok ? f.errorString().toUtf8() : data);
	});
}

void MailActions::showWeather(const QString &name)
{
	m_pat->fetchAttachment(m_view->box(), m_view->reader()->open().mid, name, [this](bool ok, const QByteArray &data) {
		if (!ok) {
			failed(tr("Couldn't open the weather file. Try again."), data);
			return;
		}
		Grib::Forecast f;
		switch (Grib::read(data, &f)) {
		case Grib::Result::Ok:
			(new WeatherWindow(f, m_settings, m_window))->show();
			break;
		case Grib::Result::Edition2:
			failed(tr("This weather file is in the GRIB 2 format, which Post73 can't read. "
				  "Save it and open it in XyGrib."));
			break;
		case Grib::Result::Unreadable:
			failed(tr("Couldn't find a forecast in this weather file. Save it and try opening it in XyGrib."));
			break;
		}
	});
}

void MailActions::openAddressBook()
{
	AddressBook d(m_window);
	connect(&d, &AddressBook::writeTo, this, [this](const QString &a) {
		MailMessage m;
		if (!a.isEmpty())
			m.to = {a};
		compose(m);
	});
	d.exec();
}
