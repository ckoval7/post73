/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "resultstrip.h"

#include <QHBoxLayout>
#include <QStyle>
#include <QVariant>

ResultStrip::ResultStrip()
{
	setObjectName("strip");
	setAttribute(Qt::WA_StyledBackground);
	m_text = new QLabel;
	m_text->setTextFormat(Qt::PlainText);
	m_text->setWordWrap(true);
	m_close = new QToolButton;
	m_close->setText(QStringLiteral("\u2715"));
	m_close->setToolTip(tr("Close"));
	m_close->setAccessibleName(tr("Close"));
	connect(m_close, &QToolButton::clicked, this, &QWidget::hide);
	auto *strip = new QHBoxLayout(this);
	strip->setContentsMargins(16, 4, 8, 4);
	strip->addWidget(m_text, 1);
	strip->addWidget(m_close);
	setMinimumHeight(40);
	hide();
}

void ResultStrip::showResult(const QString &text, bool done)
{
	m_text->setText(text);
	m_close->setVisible(done);
	if (property("done").toBool() != done) {
		setProperty("done", done);
		style()->polish(this);
	}
	setVisible(!text.isEmpty());
}
