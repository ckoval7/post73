/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "waterfall.h"

#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr int kAxis = 18;           /* Height of the frequency labels. */
constexpr float kSpanHz = 3000.0f;
constexpr float kRangeDb = 45.0f;
constexpr int kHistory = 2160;      /* Enough for the height of a 4K screen. */
constexpr float kSilentDb = 26.0f;  /* Rounding to 16 bits stays below this. */
constexpr float kBelowBand = 12.0f;
constexpr int kStretch = 40;        /* Bins, about 230 Hz: wider than a carrier. */
const QColor kGround(0x0d, 0x24, 0x36);

/* Navy to pale yellow. Brightness rises all the way, so stronger always reads
 * as brighter, also without colour vision. */
QRgb colour(float t)
{
	static const float stops[][4] = {{0.00f, 13, 36, 54},   {0.30f, 28, 74, 104},
					 {0.55f, 46, 139, 168}, {0.78f, 143, 214, 196},
					 {1.00f, 255, 245, 200}};
	t = std::clamp(t, 0.0f, 1.0f);
	int i = 0;
	while (i < 3 && t > stops[i + 1][0])
		i++;
	const float u = (t - stops[i][0]) / (stops[i + 1][0] - stops[i][0]);
	auto mix = [&](int c) { return int(stops[i][c] + u * (stops[i + 1][c] - stops[i][c])); };
	return qRgb(mix(1), mix(2), mix(3));
}

float lowerQuartile(QVector<float> v)
{
	const auto at = v.begin() + v.size() / 4;
	std::nth_element(v.begin(), at, v.end());
	return *at;
}
}

Waterfall::Waterfall(QWidget *parent) : QWidget(parent)
{
	setAccessibleName(tr("Waterfall"));
}

void Waterfall::setGeometryOf(int bins, int firstBin, float binHz)
{
	m_bins = std::max(1, bins);
	m_firstBin = firstBin;
	m_binHz = binHz;
	m_img = QImage(m_bins, kHistory, QImage::Format_RGB32);
	m_img.fill(kGround);
	m_rows = 0;
	m_haveFloor = false;
	m_floor = kSilentDb;
	update();
}

void Waterfall::setMessage(const QString &text)
{
	m_message = text;
	m_rows = 0;
	m_haveFloor = false;
	m_floor = kSilentDb;
	if (!m_img.isNull())
		m_img.fill(kGround);
	update();
}

/* Levels follow a slowly tracked noise floor, because what counts as loud
 * depends on each radio's audio level. It rises slowly, so a long transmission
 * does not fade into the background.
 *
 * A narrow receive filter leaves little or nothing outside it. Taken for the
 * noise floor, that would paint the noise inside the filter as bright as any
 * signal, so two things keep the floor up:
 * - bins the filter has silenced completely are left out, and
 * - where they still hold some noise of their own, as with a sound card, the
 *   floor stays within kBelowBand of the loudest wide stretch. */
void Waterfall::followLevels(const QVector<float> &db)
{
	QVector<float> live;
	for (float v : db)
		if (v > kSilentDb)
			live.append(v);
	if (live.size() < kStretch)
		return;     /* Muted. The noise comes back at the level it had. */

	const float quiet = lowerQuartile(live);
	float band = quiet;
	for (int i = 0; i + kStretch <= db.size(); i += kStretch / 4)
		band = std::max(band, lowerQuartile(db.mid(i, kStretch)));

	if (!m_haveFloor) {
		m_quiet = quiet;
		m_band = band;
	} else {
		m_quiet += (quiet > m_quiet ? 0.02f : 0.25f) * (quiet - m_quiet);
		/* Slower still, because a strong signal is a loud stretch too. */
		m_band += (band > m_band ? 0.003f : 0.25f) * (band - m_band);
	}
	m_haveFloor = true;
	m_floor = std::max(m_quiet, m_band - kBelowBand);
}

void Waterfall::addRow(const SpectrumRow &row)
{
	const int n = std::min(int(row.mag.size()), m_img.width());
	if (n < 4)
		return;
	QVector<float> db(n);
	for (int i = 0; i < n; i++)
		db[i] = 10.0f * std::log10(row.mag[i] + 1.0f);

	followLevels(db);

	uchar *bits = m_img.bits();
	const qsizetype stride = m_img.bytesPerLine();
	memmove(bits + stride, bits, size_t(stride) * size_t(kHistory - 1));
	auto *top = reinterpret_cast<QRgb *>(bits);
	for (int i = 0; i < n; i++)
		top[i] = colour((db[i] - m_floor) / kRangeDb);
	m_rows++;
	update();
}

void Waterfall::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	const QRectF canvas(0, 0, width(), height() - kAxis);

	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	QPainterPath round;
	round.addRoundedRect(canvas, 3, 3);
	p.setClipPath(round);
	p.fillRect(canvas, kGround);
	if (m_rows > 0) {
		/* Rows map one to one onto device pixels; scaling them would
		 * make the picture shimmer as it scrolls. */
		const qreal dpr = devicePixelRatioF();
		const int rows = std::min(int(std::ceil(canvas.height() * dpr)), kHistory);
		const qreal perHz = width() / kSpanHz;
		p.setRenderHint(QPainter::SmoothPixmapTransform);     /* Across, that is. */
		p.drawImage(QRectF(m_firstBin * m_binHz * perHz, 0, m_bins * m_binHz * perHz, rows / dpr),
			    m_img, QRectF(0, 0, m_bins, rows));
	} else {
		p.setPen(QColor(0xc3, 0xcc, 0xd4));
		p.drawText(canvas.adjusted(12, 8, -12, -8),
			   Qt::AlignCenter | Qt::TextWordWrap, m_message);
	}
	p.restore();

	QFont f = font();
	f.setPixelSize(12);
	p.setFont(f);
	p.setPen(QColor(0x4a, 0x55, 0x60));
	const QRectF axis(0, height() - kAxis, width(), kAxis);
	const int step = width() >= 560 ? 500 : 1500;
	for (int hz = 0; hz <= int(kSpanHz); hz += step) {
		const QRectF at(width() * hz / kSpanHz - 40, axis.top(), 80, kAxis);
		if (hz == 0)
			p.drawText(axis, Qt::AlignLeft | Qt::AlignBottom, tr("%1 Hz").arg(hz));
		else if (hz == int(kSpanHz))
			p.drawText(axis, Qt::AlignRight | Qt::AlignBottom, tr("%1 Hz").arg(hz));
		else
			p.drawText(at, Qt::AlignHCenter | Qt::AlignBottom, tr("%1 Hz").arg(hz));
	}
}
