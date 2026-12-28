/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "formsdialog.h"

#include <QDesktopServices>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QPointer>
#include <QSettings>
#include <QUuid>
#include <QVBoxLayout>

#include "addressbook.h"
#include "settings.h"

namespace {
constexpr int PathRole = Qt::UserRole;
constexpr int kRecent = 6;

QStringList recent()
{
	return QSettings(Files::path("window.ini"), QSettings::IniFormat).value("forms").toStringList();
}

void add(QTreeWidgetItem *under, const QJsonObject &folder, QHash<QString, QString> *names)
{
	for (const QJsonValue &v : folder["folders"].toArray()) {
		const QJsonObject o = v.toObject();
		if (o["form_count"].toInt() == 0)
			continue;
		add(new QTreeWidgetItem(under, {o["name"].toString()}), o, names);
	}
	for (const QJsonValue &v : folder["forms"].toArray()) {
		const QString name = v.toObject()["name"].toString(), path = v.toObject()["template_path"].toString();
		(new QTreeWidgetItem(under, {name}))->setData(0, PathRole, path);
		names->insert(path, name);
	}
}
}

bool isFormData(const QString &a)
{
	return a.startsWith("RMS_Express_Form_", Qt::CaseInsensitive) && a.endsWith(".xml", Qt::CaseInsensitive);
}

FormsDialog::FormsDialog(PatClient *pat, QWidget *parent) : QDialog(parent), m_pat(pat)
{
	setWindowTitle(tr("New form"));
	resize(560, 600);
	m_search = new QLineEdit;
	m_search->setPlaceholderText(tr("Search forms, for example 213 or check-in"));
	m_search->setAccessibleName(tr("Search forms"));
	m_search->setClearButtonEnabled(true);
	m_tree = new QTreeWidget;
	m_tree->setAccessibleName(tr("Forms"));
	m_tree->setHeaderHidden(true);
	m_note = new QLabel;
	m_note->setProperty("role", "caption");
	m_note->setWordWrap(true);
	m_open = new QPushButton(tr("Fill in"));
	m_open->setProperty("kind", "primary");
	m_open->setDefault(true);
	m_update = new QPushButton;
	m_update->setAutoDefault(false);
	auto *cancel = new QPushButton(tr("Cancel"));
	auto *row = new QHBoxLayout;
	row->addWidget(m_update);
	row->addStretch();
	row->addWidget(cancel);
	row->addWidget(m_open);
	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(20, 16, 20, 16);
	all->setSpacing(12);
	all->addWidget(m_search);
	all->addWidget(m_tree, 1);
	all->addWidget(m_note);
	all->addLayout(row);

	connect(m_search, &QLineEdit::textChanged, this, &FormsDialog::filter);
	connect(m_tree, &QTreeWidget::itemSelectionChanged, this, &FormsDialog::enable);
	connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this] { if (!chosen().isEmpty()) accept(); });
	connect(m_open, &QPushButton::clicked, this, &QDialog::accept);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(m_update, &QPushButton::clicked, this, &FormsDialog::download);
	connect(this, &QDialog::accepted, this, [this] {
		QStringList l = recent();
		l.removeAll(chosen());
		l.prepend(chosen());
		QSettings(Files::path("window.ini"), QSettings::IniFormat).setValue("forms", l.mid(0, kRecent));
	});
	enable();
	load();
}

QString FormsDialog::chosen() const
{
	const auto l = m_tree->selectedItems();
	return l.isEmpty() ? QString() : l.first()->data(0, PathRole).toString();
}

void FormsDialog::enable() { m_open->setEnabled(!chosen().isEmpty()); }

void FormsDialog::load()
{
	const QPointer<FormsDialog> self(this);
	m_pat->forms([self](bool ok, const QByteArray &b) {
		if (!self)
			return;
		/* Pat fails if the folder with the forms is gone. Downloading makes it. */
		self->show(ok ? QJsonDocument::fromJson(b).object() : QJsonObject());
	});
}

void FormsDialog::show(const QJsonObject &tree)
{
	m_tree->clear();
	m_any = tree["form_count"].toInt() > 0;
	m_update->setText(m_any ? tr("Check for new forms") : tr("Download forms"));
	m_update->setEnabled(true);
	m_search->setEnabled(m_any);
	if (!m_any) {
		m_note->setText(tr("Winlink's standard forms aren't on this computer yet. Download them once "
				   "over the internet and you can use them offline."));
		m_update->setFocus();
		return;
	}
	QHash<QString, QString> names;
	auto *used = new QTreeWidgetItem({tr("Recently used")});
	add(m_tree->invisibleRootItem(), tree, &names);
	for (const QString &p : recent())
		if (names.contains(p))
			(new QTreeWidgetItem(used, {names[p]}))->setData(0, PathRole, p);
	if (used->childCount()) {
		m_tree->insertTopLevelItem(0, used);
		used->setExpanded(true);
	} else {
		delete used;
	}
	m_note->setText(tr("Fill in the form in your browser. When you submit it, Post73 opens the message "
			   "here for review. Standard forms version %1.").arg(tree["version"].toString()));
	filter();
	m_search->setFocus();
}

void FormsDialog::filter()
{
	const QStringList words = m_search->text().simplified().split(' ', Qt::SkipEmptyParts);
	QTreeWidgetItem *first = nullptr;
	/* A folder whose name matches shows everything in it. */
	std::function<bool(QTreeWidgetItem *, const QString &)> visit = [&](QTreeWidgetItem *i, const QString &above) {
		const QString text = above + ' ' + i->text(0);
		const bool form = !i->data(0, PathRole).toString().isEmpty();
		bool shown = form && std::all_of(words.begin(), words.end(), [&](const QString &w) {
			return text.contains(w, Qt::CaseInsensitive);
		});
		if (shown && !first)
			first = i;
		for (int n = 0; n < i->childCount(); n++)
			shown |= visit(i->child(n), text);
		i->setHidden(!shown);
		if (!form && !words.isEmpty())
			i->setExpanded(shown);
		return shown;
	};
	for (int n = 0; n < m_tree->topLevelItemCount(); n++)
		visit(m_tree->topLevelItem(n), {});
	if (!words.isEmpty() && first)
		m_tree->setCurrentItem(first);
	else if (!words.isEmpty())
		m_tree->clearSelection();
	enable();
}

void FormsDialog::download()
{
	m_update->setEnabled(false);
	m_note->setText(tr("Downloading\u2026"));
	const QPointer<FormsDialog> self(this);
	m_pat->updateForms([self](bool ok, const QByteArray &b) {
		if (!self)
			return;
		if (!ok) {
			self->m_update->setEnabled(true);
			self->m_note->setText(tr("Couldn't download the forms. Check your internet connection "
						 "and try again. %1").arg(QString::fromUtf8(b)));
			return;
		}
		if (self->m_any && QJsonDocument::fromJson(b).object()["action"].toString() == "none") {
			self->m_update->setEnabled(true);
			self->m_note->setText(tr("You have the latest forms."));
			return;
		}
		self->load();
	});
}

QString FormWait::newKey() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

FormWait::FormWait(PatClient *pat, const QUrl &url, const QString &key, QWidget *parent)
	: QDialog(parent), m_pat(pat), m_url(url), m_key(key)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(tr("New form"));
	setMinimumWidth(460);
	auto *text = new QLabel(tr("Fill in the form and submit it in your browser. "
				   "You can then review the message here and put it in the outbox."));
	text->setWordWrap(true);
	auto *again = new QPushButton(tr("Open the form again"));
	again->setAutoDefault(false);
	auto *cancel = new QPushButton(tr("Cancel"));
	cancel->setAutoDefault(false);
	auto *row = new QHBoxLayout;
	row->addWidget(again);
	row->addStretch();
	row->addWidget(cancel);
	auto *all = new QVBoxLayout(this);
	all->setContentsMargins(22, 18, 22, 18);
	all->setSpacing(14);
	all->addWidget(text);
	all->addLayout(row);
	connect(again, &QPushButton::clicked, this, [this] { QDesktopServices::openUrl(m_url); });
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	m_timer.setInterval(1000);
	connect(&m_timer, &QTimer::timeout, this, &FormWait::look);
	m_timer.start();
	QDesktopServices::openUrl(m_url);
}

void FormWait::look()
{
	const QPointer<FormWait> self(this);
	m_pat->filledForm(m_key, [self](bool ok, const QByteArray &b) {
		if (!self || !ok || self->m_done)
			return;
		self->m_done = true;
		self->m_timer.stop();
		const QJsonObject o = QJsonDocument::fromJson(b).object();
		MailMessage m;
		m.to = AddressBook::addresses(o["msg_to"].toString());
		m.cc = AddressBook::addresses(o["msg_cc"].toString());
		m.subject = o["msg_subject"].toString().trimmed();
		m.body = o["msg_body"].toString().replace("\r\n", "\n");
		m.formKey = self->m_key;
		emit self->filled(m);
		self->accept();
	});
}
