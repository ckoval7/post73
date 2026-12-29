/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "mailview.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPainter>
#include <QPushButton>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <algorithm>

#include "formsdialog.h"
#include "gateways.h"
#include "mailfolders.h"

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
}

MailView::MailView(const Settings &s, const Station *station, PatClient *pat, QWidget *parent)
	: QWidget(parent), m_settings(s), m_station(station), m_pat(pat)
{
	buildFolders();
	buildList();
	auto *split = new QSplitter(Qt::Vertical);
	split->setChildrenCollapsible(false);
	split->addWidget(m_table);
	split->addWidget(buildReader());
	split->setSizes({200, 260});
	split->setStretchFactor(0, 2);
	split->setStretchFactor(1, 3);

	setMinimumHeight(200);
	auto *mail = new QHBoxLayout(this);
	mail->setContentsMargins(0, 0, 0, 0);
	mail->setSpacing(0);
	mail->addWidget(m_folders);
	mail->addWidget(split, 1);
	connectParts();
}

void MailView::buildFolders()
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
}

void MailView::buildList()
{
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
}

QWidget *MailView::buildReader()
{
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
	auto *reader = new QWidget;
	reader->setObjectName("reader");
	auto *r = new QVBoxLayout(reader);
	r->setContentsMargins(24, 18, 24, 12);
	r->setSpacing(10);
	r->addWidget(m_subject);
	r->addWidget(m_meta);
	r->addWidget(m_files);
	r->addWidget(m_text, 1);
	r->addWidget(m_empty, 1);
	return reader;
}

void MailView::connectParts()
{
	connect(m_folders, &QListWidget::customContextMenuRequested, this, &MailView::folderMenu);
	connect(m_folders, &QListWidget::currentRowChanged, this, [this] {
		m_keep.clear();
		clearReader();
		loadFolder();
	});
	connect(m_table, &QTableView::customContextMenuRequested, this, [this](const QPoint &p) {
		if (m_table->indexAt(p).isValid())
			emit messageMenu(m_table->viewport()->mapToGlobal(p));
	});
	connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this,
		[this] { selectionChanged(); });
	connect(m_table, &QTableView::doubleClicked, this, [this] {
		MailMessage m;
		if (folder() == Drafts && selected(&m))
			emit draftOpened(m);
	});
}

void MailView::search(const QString &text)
{
	m_search = text.trimmed();
	m_filter->setFilterFixedString(m_search);
	selectionChanged();
}

void MailView::selectAll()
{
	if (m_table->hasFocus()) {
		m_table->selectAll();
		return;
	}
	m_text->setFocus();
	m_text->selectAll();
}

MailView::Folder MailView::folder() const { return Folder(qBound(0, m_folders->currentRow(), int(Own))); }

QString MailView::box() const { return folder() == Own ? m_folders->currentItem()->text() : box(folder()); }

QString MailView::boxDir(const QString &box) const
{
	return QStringLiteral("%1/%2/%3").arg(m_station->mailboxDir(), m_settings.callsign, box);
}

QString MailView::box(Folder f)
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

void MailView::refresh()
{
	loadFolder();
	updateCounts();
}

void MailView::loadFolder()
{
	const Folder f = folder();
	if (f == Drafts) {
		showList(MailFolders::drafts());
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

void MailView::showList(const QList<MailMessage> &list)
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

bool MailView::selected(MailMessage *m) const
{
	const QList<MailMessage> l = selection();
	if (l.size() != 1)
		return false;
	*m = l.first();
	return true;
}

QList<MailMessage> MailView::selection() const
{
	QList<MailMessage> l;
	for (const QModelIndex &i : m_table->selectionModel()->selectedRows())
		l << m_model->at(m_filter->mapToSource(i).row());
	return l;
}

void MailView::selectionChanged()
{
	MailMessage m;
	if (!selected(&m)) {
		m_keep.clear();
		clearReader();
		if (const auto n = selection().size(); n > 1)
			m_empty->setText(tr("%1 messages selected.").arg(n));
		emit changed();
		return;
	}
	const bool already = m_open.mid == m.mid && m_keep == m.mid;
	m_keep = m.mid;
	emit changed();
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
		emit changed();
		if (m.unread) {
			m_pat->setRead(b, m.mid, true, [this](bool, const QByteArray &) { updateCounts(); });
			const int row = m_model->find(m.mid);
			if (row >= 0)
				m_model->markRead(row, true);
		}
	});
}

void MailView::showMessage(const MailMessage &m)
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

	showFiles(m.files);
	m_subject->show();
	m_meta->show();
	m_text->show();
	m_empty->hide();
}

void MailView::showFiles(const QList<Attachment> &files)
{
	auto *row = static_cast<QHBoxLayout *>(m_files->layout());
	while (QLayoutItem *i = row->takeAt(0)) {
		if (i->widget())
			i->widget()->deleteLater();
		delete i;
	}
	for (const Attachment &a : files) {
		const bool form = isFormData(a.name);
		auto *b = new QPushButton(QIcon(form ? ":/icons/form.svg" : ":/icons/attach.svg"),
					  form ? tr("Show the form")
					       : QStringLiteral("%1 (%2)").arg(a.name, sizeText(a.size)));
		b->setToolTip(form ? tr("View the completed form in your web browser")
				   : tr("Save this attachment"));
		b->setEnabled(folder() != Drafts);
		connect(b, &QPushButton::clicked, this, [this, form, name = a.name] {
			if (form)
				emit formOpened(name);
			else
				emit attachmentOpened(name);
		});
		row->addWidget(b);
	}
	row->addStretch();
	m_files->setVisible(!files.isEmpty());
}

void MailView::clearReader()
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
	else if (!m_search.isEmpty())
		m_empty->setText(tr("No messages in this folder match your search."));
	else if (folder() == Outbox)
		m_empty->setText(tr("Nothing is waiting to be sent."));
	else
		m_empty->setText(tr("This folder is empty."));
}

void MailView::updateCounts()
{
	auto set = [this](int f, int n) {
		m_folders->item(f)->setData(CountRole, n);
		m_folders->item(f)->setData(Qt::AccessibleTextRole,
			n ? tr("%1, %2").arg(m_folders->item(f)->text()).arg(n) : m_folders->item(f)->text());
	};
	set(Drafts, int(MailFolders::drafts().size()));
	if (!m_pat->ready())
		return;
	m_pat->list("in", [set](bool ok, const QList<MailMessage> &l) {
		if (ok)
			set(Inbox, int(std::count_if(l.begin(), l.end(), [](const MailMessage &m) { return m.unread; })));
	});
	m_pat->list("out", [this, set](bool ok, const QList<MailMessage> &l) {
		if (!ok)
			return;
		set(Outbox, int(l.size()));
		emit outboxCounted(int(l.size()));
	});
}

void MailView::loadFolders()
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
