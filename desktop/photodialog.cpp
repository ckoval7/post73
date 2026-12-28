/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "photodialog.h"

#include <QBuffer>
#include <QButtonGroup>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QImageReader>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

#include "mailmodel.h"

namespace {
constexpr qint64 kSmall = 25 * 1024;      /* Not worth asking about. */
constexpr int kQuality = 50;

QByteArray jpeg(const QImage &from, int side)
{
	QImage i = from.width() > side || from.height() > side
		? from.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation) : from;
	if (i.hasAlphaChannel()) {             /* JPEG would make it black. */
		QImage flat(i.size(), QImage::Format_RGB32);
		flat.fill(Qt::white);
		QPainter(&flat).drawImage(0, 0, i);
		i = flat;
	}
	QByteArray out;
	QBuffer b(&out);
	b.open(QIODevice::WriteOnly);
	return i.save(&b, "JPG", kQuality) ? out : QByteArray();
}
}

PhotoDialog::Result PhotoDialog::shrink(const QString &path, Attachment *out, QWidget *parent)
{
	const QFileInfo info(path);
	QImageReader r(path);
	r.setAutoTransform(true);              /* Phones store photos sideways. */
	if (info.size() <= kSmall || !r.canRead() || r.supportsAnimation())
		return AsIs;
	const QImage image = r.read();
	if (image.isNull())
		return AsIs;

	const struct { int side; QString name; } sizes[] = {
		{480, tr("Small")}, {800, tr("Medium")}, {1280, tr("Large")}};
	QDialog d(parent);
	d.setWindowTitle(tr("Attach a photo"));
	d.setMinimumWidth(440);
	auto *l = new QVBoxLayout(&d);
	l->setContentsMargins(22, 18, 22, 18);
	l->setSpacing(12);
	auto *text = new QLabel(tr("%1 is %2. A smaller copy takes much less time on the air.")
					.arg(info.fileName(), sizeText(info.size())));
	text->setTextFormat(Qt::PlainText);
	text->setWordWrap(true);
	l->addWidget(text);
	QList<QByteArray> made;
	auto *group = new QButtonGroup(&d);
	for (const auto &s : sizes) {
		const QByteArray j = jpeg(image, s.side);
		if (j.isEmpty() || j.size() >= info.size())
			continue;
		if (!made.isEmpty() && j.size() == made.last().size())
			break;                 /* The picture is no larger than this. */
		auto *b = new QRadioButton(tr("%1, %2").arg(s.name, sizeText(j.size())));
		group->addButton(b, int(made.size()));
		l->addWidget(b);
		made << j;
	}
	if (made.isEmpty())
		return AsIs;
	auto *asIs = new QRadioButton(tr("Original, %1").arg(sizeText(info.size())));
	group->addButton(asIs, int(made.size()));
	l->addWidget(asIs);
	group->button(0)->setChecked(true);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
	buttons->addButton(tr("Attach"), QDialogButtonBox::AcceptRole)->setDefault(true);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
	l->addWidget(buttons);
	if (d.exec() != QDialog::Accepted)
		return Cancelled;
	if (group->checkedId() >= made.size())
		return AsIs;
	out->name = info.completeBaseName() + ".jpg";
	out->data = made[group->checkedId()];
	out->size = out->data.size();
	return Shrunk;
}
