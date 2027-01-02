/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "radiopanel.h"

#include <QDateTime>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QPainter>
#include <QStackedLayout>
#include <QStyle>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace {
/* Peak, dB below full scale. The modem works in 16-bit samples, so a peak under
 * about -62 dB is only a couple of dozen steps high. Audio arriving over TCI has no
 * sound card noise under it and is fine down to there. */
constexpr float kQuietDb = -62, kLoudDb = -4;

class LevelBar : public QWidget {
public:
	explicit LevelBar(QWidget *p) : QWidget(p) { setFixedHeight(10); }
	void set(float fraction, const QColor &c)
	{
		m_f = fraction;
		m_c = c;
		update();
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0xd5, 0xdb, 0xe1));
		p.drawRoundedRect(rect(), 2, 2);
		p.setBrush(m_c);
		p.drawRoundedRect(QRectF(0, 0, width() * m_f, height()), 2, 2);
	}

private:
	float m_f = 0;
	QColor m_c;
};

/* One block for each gateway: those that didn't answer, this one, those to come. */
class StepBar : public QWidget {
public:
	explicit StepBar(QWidget *p) : QWidget(p) { setFixedHeight(8); }
	void set(const RadioPanel::Activity &a)
	{
		m_steps = a.steps;
		m_connected = a.connected;
		update();
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		if (m_steps.isEmpty())
			return;
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		p.setPen(Qt::NoPen);
		const double each = std::min(double(width()) / m_steps.size(), 64.0);
		double gap = 0;
		if (each >= 8)
			gap = 3;
		else if (each >= 4)
			gap = 1;
		for (int i = 0; i < m_steps.size(); i++) {
			using A = RadioPanel::Activity;
			QColor color(0x1b, 0x5a, 0x9e);
			if (m_steps[i] == A::Tried)
				color = QColor(0x7d, 0x8a, 0x96);
			else if (m_steps[i] == A::Ahead)
				color = QColor(0xbf, 0xcf, 0xe0);
			else if (m_connected)
				color = QColor(0x2f, 0x8a, 0x57);
			p.setBrush(color);
			/* This one stands out by its height too, not only by color. */
			const double inset = m_steps[i] == A::Now ? 0 : 2;
			p.drawRoundedRect(QRectF(i * each, inset, std::max(each - gap, 1.0), height() - 2 * inset), 2, 2);
		}
	}

private:
	QList<RadioPanel::Activity::Step> m_steps;
	bool m_connected = false;
};

/* A line that is cut short with an ellipsis when there is no room for it. */
class ElidedLabel : public QLabel {
public:
	QSize minimumSizeHint() const override { return {40, QLabel::minimumSizeHint().height()}; }

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setPen(palette().color(QPalette::WindowText));
		p.drawText(contentsRect(), Qt::AlignLeft | Qt::AlignVCenter,
			   fontMetrics().elidedText(text(), Qt::ElideRight, contentsRect().width()));
	}
};

QVBoxLayout *captioned(const QString &caption, QWidget *w)
{
	auto *l = new QVBoxLayout;
	auto *label = new QLabel(caption);
	label->setProperty("role", "caption");
	label->setBuddy(w);
	l->setSpacing(4);
	l->addWidget(label);
	l->addWidget(w);
	return l;
}
}

RadioPanel::RadioPanel(QWidget *parent) : QWidget(parent)
{
	setObjectName("radioPanel");
	setAttribute(Qt::WA_StyledBackground);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

	m_waterfall = new Waterfall(this);

	m_freq = new QLabel;
	m_freq->setObjectName("frequency");
	m_radio = new QLabel;
	m_radio->setProperty("role", "caption");
	m_modem = new QToolButton;
	m_modem->setObjectName("modem");
	m_modem->setPopupMode(QToolButton::InstantPopup);
	m_modem->setToolTip(tr("Switch to another modem"));
	m_modem->setFocusPolicy(Qt::TabFocus);
	m_bar = new LevelBar(this);
	m_bar->setAccessibleName(tr("Receive level"));
	m_levelText = new QLabel;
	m_levelText->setFixedHeight(18);
	auto *receive = new QLabel(tr("Receive"));
	receive->setStyleSheet("font-size: 13px");
	auto *level = new QHBoxLayout;
	level->setSpacing(8);
	level->addWidget(receive);
	level->addWidget(m_bar, 1);
	auto *middle = new QVBoxLayout;
	middle->setSpacing(8);
	middle->addWidget(m_freq);
	auto *radio = new QHBoxLayout;
	radio->setSpacing(8);
	radio->addWidget(m_modem);
	radio->addWidget(m_radio, 1);
	middle->addLayout(radio);
	middle->addLayout(level);
	middle->addWidget(m_levelText);
	auto *reports = new QGridLayout;
	reports->setContentsMargins(0, 0, 0, 0);
	reports->setHorizontalSpacing(8);
	reports->setVerticalSpacing(4);
	reports->setColumnStretch(1, 1);
	auto cell = [reports](int row, int column) {
		auto *l = new QLabel;
		l->setStyleSheet(column ? "font-size: 13px; font-weight: 600" : "font-size: 13px");
		l->setFixedHeight(18);          /* Also while empty, so that nothing moves. */
		reports->addWidget(l, row, column);
		return l;
	};
	m_receivedName = cell(0, 0);
	m_received = cell(0, 1);
	m_reportedName = cell(1, 0);
	m_reported = cell(1, 1);
	middle->addLayout(reports);
	middle->addStretch();
	auto *middleBox = new QWidget;
	middleBox->setFixedWidth(230);
	middle->setContentsMargins(0, 0, 0, 0);
	middleBox->setLayout(middle);

	m_gateway = new QComboBox;
	m_gateway->setMinimumWidth(180);
	m_gateway->setMaximumWidth(300);
	m_gateway->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	m_what = new QComboBox;
	m_what->setMinimumWidth(150);
	m_what->setMaximumWidth(200);
	m_what->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	m_what->addItems({tr("Everything waiting"), tr("Headers first")});
	m_what->setItemData(1, tr("Shows a list of waiting messages to choose from"), Qt::ToolTipRole);
	auto *choiceBox = new QWidget;
	auto *choices = new QHBoxLayout;
	choices->setContentsMargins(0, 0, 0, 0);
	choices->setSpacing(12);
	choices->addLayout(captioned(tr("Gateway"), m_gateway), 3);
	choices->addLayout(captioned(tr("Send and receive"), m_what), 2);
	choices->addStretch();
	auto *choiceRows = new QVBoxLayout(choiceBox);
	choiceRows->setContentsMargins(0, 0, 0, 0);
	choiceRows->addLayout(choices);
	choiceRows->addStretch();

	m_card = new QWidget;
	m_card->setObjectName("activity");
	m_card->setAttribute(Qt::WA_StyledBackground);
	m_headline = new ElidedLabel;
	m_detail = new ElidedLabel;
	m_steps = new StepBar(m_card);
	m_footnote = new ElidedLabel;
	m_footnote->setProperty("role", "caption");
	auto *card = new QVBoxLayout(m_card);
	card->setContentsMargins(14, 7, 14, 7);
	card->setSpacing(4);
	card->addStretch();
	card->addWidget(m_headline);
	card->addWidget(m_detail);
	card->addWidget(m_steps);
	card->addWidget(m_footnote);
	card->addStretch();

	auto *top = new QWidget;
	top->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	m_top = new QStackedLayout(top);
	m_top->addWidget(choiceBox);
	m_top->addWidget(m_card);

	m_connect = new QPushButton(tr("Connect"));
	m_connect->setProperty("big", true);
	m_connect->setProperty("kind", "primary");
	m_connect->setMinimumWidth(116);
	m_find = new QPushButton(tr("Find a gateway"));
	m_find->setProperty("big", true);
	m_skip = new QPushButton(tr("Skip this gateway"));
	m_skip->setProperty("big", true);
	m_skip->setToolTip(tr("Go on to the next gateway"));
	m_skip->hide();
	m_note = new QLabel;
	m_note->setProperty("role", "caption");
	m_note->setWordWrap(true);
	auto *buttons = new QHBoxLayout;
	buttons->setSpacing(12);
	buttons->addWidget(m_connect);
	buttons->addWidget(m_find);
	buttons->addWidget(m_skip);
	buttons->addWidget(m_note, 1);

	auto *right = new QVBoxLayout;
	right->setSpacing(10);
	right->addWidget(top);
	right->addLayout(buttons);
	right->addStretch();

	auto *all = new QHBoxLayout(this);
	all->setContentsMargins(16, 12, 16, 12);
	all->setSpacing(20);
	all->addWidget(m_waterfall, 0, Qt::AlignTop);
	all->addWidget(middleBox);
	all->addLayout(right, 1);

	connect(m_connect, &QPushButton::clicked, this, [this] {
		if (m_session == Session::None)
			emit connectPressed();
		else
			emit stopPressed();
	});
	connect(m_find, &QPushButton::clicked, this, &RadioPanel::findPressed);
	connect(m_skip, &QPushButton::clicked, this, &RadioPanel::skipPressed);
	connect(m_gateway, &QComboBox::activated, this, [this](int i) {
		if (i == m_gateways.size()) {
			m_gateway->setCurrentIndex(m_gateways.isEmpty() ? -1 : 0);
			emit findPressed();
		}
	});
	connect(m_what, &QComboBox::activated, this,
		[this](int i) { emit headersFirstChanged(i == 1); });

	fit();
	setFrequency(0);
	clearLevel();
	m_gateway->setCurrentIndex(-1);
	setSession(Session::None, false);
}

void RadioPanel::setRadio(const QString &modem, const QString &radio)
{
	m_modem->setText(modem);
	m_modem->setAccessibleName(tr("Modem: %1").arg(modem));
	m_radio->setText(radio);
}

void RadioPanel::setFrequency(quint64 hz)
{
	m_freq->setText(hz ? frequencyText(hz) : QStringLiteral("--.---.---"));
}

void RadioPanel::clearLevel()
{
	m_shown = -90;
	static_cast<LevelBar *>(m_bar)->set(0, Qt::transparent);
	m_levelText->clear();
	m_levelText->setToolTip({});
	m_bar->setToolTip({});
	m_lastText = 0;
}

void RadioPanel::setLevel(float, float peak)
{
	const float db = 20.0f * std::log10(std::max(peak, 1e-6f));
	m_shown = std::max(db, m_shown - 1.5f);      /* Rises at once, falls slowly. */
	/* Judged now and then, not on every block: words that flicker cannot be
	 * read, and the bar's color must agree with them. */
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	if (now - m_lastText >= 700) {
		m_lastText = now;
		QString words = tr("Level is good"), tip;
		const char *bar = "#2f8a57";
		const char *text = "#1f6b41";
		if (m_shown < kQuietDb) {
			words = tr("Too quiet");
			bar = "#8a6100";
			text = "#7a5600";
		} else if (m_shown > kLoudDb) {
			words = tr("Too loud. Turn down radio audio.");
			tip = tr("Turn down the audio output level on your radio first. If it's still "
				 "too loud, turn down the input level on your computer.");
			bar = "#b3261e";
			text = "#b3261e";
		}
		m_barColour = QColor(bar);
		m_levelText->setText(words);
		m_levelText->setToolTip(tip);
		m_bar->setToolTip(tip);
		m_levelText->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 600; color: %1").arg(text));
	}
	static_cast<LevelBar *>(m_bar)->set(std::clamp((m_shown + 80) / 80, 0.0f, 1.0f), m_barColour);
}

/* Dire Wolf wants about 50, and warns above 110. Here 50 is in the middle of what
 * counts as good, and each packet is shown by itself. */
void RadioPanel::setPacketLevel(int level)
{
	constexpr double kLoud = 110, kQuiet = 10;
	const double at = std::log(std::max(level, 1) / kQuiet) / std::log(kLoud / kQuiet);
	clearLevel();
	setLevel(0, float(std::pow(10, (kQuietDb + at * (kLoudDb - kQuietDb)) / 20)));
}

void RadioPanel::setGateways(const GatewayLog &log, const QString &modem)
{
	const QList<Gateway> list = log.choices(modem);
	m_gateways = list;
	m_gateway->clear();
	for (const Gateway &g : list)
		m_gateway->addItem(log.isFavorite(g) ? QStringLiteral("\u2605 ") + g.label() : g.label());
	m_gateway->addItem(tr("Choose another gateway"));
	m_gateway->setPlaceholderText(tr("None chosen yet"));
	m_gateway->setCurrentIndex(list.isEmpty() ? -1 : 0);
}

bool RadioPanel::currentGateway(Gateway *g) const
{
	const int i = m_gateway->currentIndex();
	if (i < 0 || i >= m_gateways.size())
		return false;
	*g = m_gateways[i];
	return true;
}

void RadioPanel::setHeadersFirst(bool on) { m_what->setCurrentIndex(on ? 1 : 0); }

void RadioPanel::setSession(Session s, bool canConnect, bool internet)
{
	m_session = s;
	const bool idle = s == Session::None;
	QString button = tr("Disconnect");
	if (idle)
		button = tr("Connect");
	else if (s == Session::Ending)
		button = tr("Stop now");
	else if (s == Session::Calling)
		button = internet ? tr("Stop") : tr("Stop calling");
	m_connect->setText(button);
	m_connect->setEnabled(!idle || canConnect);
	m_gateway->setEnabled(idle);
	m_modem->setEnabled(idle);
	m_what->setEnabled(idle);
	m_find->setEnabled(idle);
}

/* In the place of Find a gateway, which can't be used during a call. */
void RadioPanel::setSkip(bool shown, bool on)
{
	m_find->setVisible(!shown);
	m_skip->setVisible(shown);
	m_skip->setEnabled(on);
}

void RadioPanel::setSignals(const QString &received, const QString &reported, bool talking)
{
	const QString unknown = QStringLiteral("\u2013");
	QString hereName, here, thereName, there, theirs;
	if (talking || !received.isEmpty()) {
		hereName = talking ? tr("You hear them") : tr("Signal heard");
		here = tr("This shows how far the last signal was above the noise in a 3 kHz channel. "
			  "Other programs measure this differently, so you can't compare it with an FT8 report.");
	}
	if (talking) {
		here += tr("\nIt says \"not readable\" when the modem has missed most of the recent data. "
			   "The other station sends missed data again.");
		thereName = tr("They hear you");
		theirs = reported.isEmpty() ? unknown : reported;
		there = tr("This says \"not readable\" when the other station has missed most of the data you sent "
			   "recently. Post73 sends missed data again.\nYou'll see this after you send some mail.");
	}
	m_receivedName->setText(hereName);
	m_received->setText(received.isEmpty() && talking ? unknown : received);
	m_reportedName->setText(thereName);
	m_reported->setText(theirs);
	for (QLabel *l : {m_receivedName, m_received})
		l->setToolTip(here);
	for (QLabel *l : {m_reportedName, m_reported})
		l->setToolTip(there);
}

/* The waterfall takes the shape it has at the least height, as far as the rest
 * leaves room beside it. */
void RadioPanel::fit()
{
	const QMargins m = contentsMargins() + layout()->contentsMargins();
	const QSize least = m_waterfall->sizeHint();
	const int high = m_leastHeight ? height() - m.top() - m.bottom() : least.height();
	const double scale = m_leastHeight ? std::clamp(double(height()) / m_leastHeight, 1.0, 1.8) : 1;
	const int room = width() - m.left() - m.right() - 230 - 2 * layout()->spacing();
	const int wide = std::min(least.width() * high / least.height(), std::max({room - 520, std::min(least.width(), room - 350), 240}));
	m_waterfall->setFixedSize(wide, std::max(high, least.height()));
	if (std::abs(scale - m_scale) < 0.02)
		return;
	m_scale = scale;
	auto size = [](QLabel *l, double px) {
		l->setStyleSheet(QStringLiteral("font-size: %1px; font-weight: 600").arg(std::lround(px)));
	};
	size(m_freq, 28 * std::min(m_scale, 1.4));     /* Its column is only so wide. */
	size(m_headline, 18 * m_scale);
	size(m_detail, 14 * m_scale);
	m_steps->setFixedHeight(int(std::lround(8 * m_scale)));
	/* Room for all its lines, also while there are fewer, so that nothing moves. */
	const QMargins c = m_card->layout()->contentsMargins();
	int tall = m_steps->height() + c.top() + c.bottom() + 3 * m_card->layout()->spacing();
	for (const QLabel *l : {m_headline, m_detail, m_footnote}) {
		l->ensurePolished();      /* It may not have been shown yet. */
		tall += l->sizeHint().height();
	}
	/* Not on the card: a hidden widget does not tell the layout. */
	m_top->parentWidget()->setMinimumHeight(tall);
}

void RadioPanel::resizeEvent(QResizeEvent *e)
{
	QWidget::resizeEvent(e);
	fit();
}

/* The fonts are known only now. The least height is kept from here on, or the
 * panel could not be made smaller again once its contents had grown. */
void RadioPanel::showEvent(QShowEvent *e)
{
	QWidget::showEvent(e);
	if (m_leastHeight)
		return;
	m_scale = 0;
	fit();
	layout()->activate();
	m_leastHeight = layout()->minimumSize().height();
	setMinimumHeight(m_leastHeight);
	fit();
}

void RadioPanel::setActivity(const Activity &a)
{
	m_activity = a;
	m_headline->setText(a.headline);
	m_detail->setText(a.detail);
	m_footnote->setText(a.footnote);
	m_card->setToolTip(a.tip);
	m_card->setAccessibleName(a.headline);
	m_card->setAccessibleDescription(a.detail + ' ' + a.footnote);
	static_cast<StepBar *>(m_steps)->set(a);
	m_steps->setVisible(!a.steps.isEmpty());
	m_detail->setVisible(!a.detail.isEmpty());
	m_footnote->setVisible(!a.footnote.isEmpty());
	if (m_card->property("connected").toBool() != a.connected) {
		m_card->setProperty("connected", a.connected);
		m_card->style()->polish(m_card);
	}
	m_top->setCurrentIndex(a.headline.isEmpty() ? 0 : 1);
}

void RadioPanel::setNote(const QString &text, const QString &tip)
{
	m_note->setText(text);
	m_note->setToolTip(tip);
}
