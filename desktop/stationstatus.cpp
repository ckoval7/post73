/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "stationstatus.h"

#include <QPainter>

StationStatus::StationStatus(QStatusBar *bar) : QObject(bar)
{
	m_dot = new QLabel;
	m_dot->setObjectName("stationDot");
	m_dot->setFixedWidth(26);
	m_radio = new QLabel;
	m_channel = new QLabel;
	m_session = new QLabel;
	m_last = new QLabel;
	bar->setSizeGripEnabled(false);
	bar->addWidget(m_dot);
	bar->addWidget(m_radio);
	bar->addWidget(m_channel);
	bar->addWidget(m_session, 1);
	bar->addPermanentWidget(m_last);
}

void StationStatus::setRadio(bool up, const QString &text)
{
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
	m_radio->setText(text);
	m_channel->clear();
}

void StationStatus::setChannel(const LinkStatus &s)
{
	if (s.ptt)
		m_channel->setText(tr("Transmitting"));
	else
		m_channel->setText(s.busy ? tr("Channel busy") : tr("Channel clear"));
}
