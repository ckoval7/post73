#include "radiopanel.h"

#include <QDateTime>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QPainter>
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
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

	m_waterfall = new Waterfall(this);

	m_freq = new QLabel;
	m_freq->setObjectName("frequency");
	m_radio = new QLabel;
	m_radio->setProperty("role", "caption");
	m_bar = new LevelBar(this);
	m_bar->setAccessibleName(tr("Receive level"));
	m_levelText = new QLabel;
	auto *receive = new QLabel(tr("Receive"));
	receive->setStyleSheet("font-size: 13px");
	auto *level = new QHBoxLayout;
	level->setSpacing(8);
	level->addWidget(receive);
	level->addWidget(m_bar, 1);
	auto *middle = new QVBoxLayout;
	middle->setSpacing(8);
	middle->addWidget(m_freq);
	middle->addWidget(m_radio);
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
	m_gateway->setFixedWidth(300);
	m_what = new QComboBox;
	m_what->setFixedWidth(200);
	m_what->addItems({tr("Everything waiting"), tr("Headers first")});
	m_what->setItemData(1, tr("Shows a list of waiting messages to choose from"), Qt::ToolTipRole);
	auto *choices = new QHBoxLayout;
	choices->setSpacing(12);
	choices->addLayout(captioned(tr("Gateway"), m_gateway));
	choices->addLayout(captioned(tr("Send and receive"), m_what));
	choices->addStretch();

	m_connect = new QPushButton(tr("Connect"));
	m_connect->setProperty("big", true);
	m_connect->setProperty("kind", "primary");
	m_connect->setMinimumWidth(116);
	m_find = new QPushButton(tr("Find a gateway"));
	m_find->setProperty("big", true);
	m_note = new QLabel;
	m_note->setProperty("role", "caption");
	m_note->setWordWrap(true);
	auto *buttons = new QHBoxLayout;
	buttons->setSpacing(12);
	buttons->addWidget(m_connect);
	buttons->addWidget(m_find);
	buttons->addWidget(m_note, 1);

	auto *right = new QVBoxLayout;
	right->setSpacing(10);
	right->addLayout(choices);
	right->addStretch();
	right->addLayout(buttons);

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
	connect(m_gateway, &QComboBox::activated, this, [this](int i) {
		if (i == m_gateways.size()) {
			m_gateway->setCurrentIndex(m_gateways.isEmpty() ? -1 : 0);
			emit findPressed();
		}
	});
	connect(m_what, &QComboBox::activated, this,
		[this](int i) { emit headersFirstChanged(i == 1); });

	setFrequency(0);
	clearLevel();
	m_gateway->setCurrentIndex(-1);
	setSession(Session::None, false);
}

void RadioPanel::setRadio(const QString &text) { m_radio->setText(text); }

void RadioPanel::setFrequency(quint64 hz)
{
	m_freq->setText(hz ? frequencyText(hz) : QStringLiteral("--.---.---"));
}

void RadioPanel::clearLevel()
{
	m_shown = -90;
	static_cast<LevelBar *>(m_bar)->set(0, Qt::transparent);
	m_levelText->clear();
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
		const bool quiet = m_shown < kQuietDb, loud = m_shown > kLoudDb;
		m_barColour = QColor(quiet ? "#8a6100" : loud ? "#b3261e" : "#2f8a57");
		m_levelText->setText(quiet ? tr("Too quiet") : loud ? tr("Too loud") : tr("Level is good"));
		m_levelText->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 600; color: %1")
						   .arg(quiet ? "#7a5600" : loud ? "#b3261e" : "#1f6b41"));
	}
	static_cast<LevelBar *>(m_bar)->set(std::clamp((m_shown + 80) / 80, 0.0f, 1.0f), m_barColour);
}

void RadioPanel::setGateways(const GatewayLog &log, const QString &modem)
{
	const QList<Gateway> list = m_gateways = log.choices(modem);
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
	m_connect->setText(idle ? tr("Connect") : s == Session::Calling ? (internet ? tr("Stop") : tr("Stop calling"))
			   : s == Session::Ending ? tr("Stop now") : tr("Disconnect"));
	m_connect->setEnabled(!idle || canConnect);
	m_gateway->setEnabled(idle);
	m_what->setEnabled(idle);
	m_find->setEnabled(idle);
}

void RadioPanel::setSignals(const QString &received, const QString &reported, bool talking)
{
	const QString unknown = QStringLiteral("\u2013");
	const bool any = talking || !received.isEmpty();
	m_receivedName->setText(!any ? QString() : talking ? tr("You hear them") : tr("Signal heard"));
	m_received->setText(received.isEmpty() && any ? unknown : received);
	m_reportedName->setText(talking ? tr("They hear you") : QString());
	m_reported->setText(!talking ? QString() : reported.isEmpty() ? unknown : reported);
	const QString here = !any ? QString()
		: tr("This shows how far the signal is above the noise in a 3 kHz channel and how well "
		     "the modem decoded the last data.\nOther programs measure this differently. "
		     "You can't compare this dB reading with an FT8 report.");
	const QString there = !talking ? QString()
		: tr("The other station reports how well it decoded your last data frame.\n"
		     "You'll see its report after you send some mail.");
	for (QLabel *l : {m_receivedName, m_received})
		l->setToolTip(here);
	for (QLabel *l : {m_reportedName, m_reported})
		l->setToolTip(there);
}

void RadioPanel::setNote(const QString &text, const QString &tip)
{
	m_note->setText(text);
	m_note->setToolTip(tip);
}
