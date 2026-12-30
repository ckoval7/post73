/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QImage>
#include <QWidget>

#include "telemetrytypes.h"

/** What the receiver hears, 0 to 3000 Hz, newest at the top. */
class Waterfall : public QWidget {
	Q_OBJECT
public:
	explicit Waterfall(QWidget *parent = nullptr);
	void setGeometryOf(int bins, int firstBin, float binHz);
	void addRow(const SpectrumRow &row);
	void setMessage(const QString &text);   /**< Shown until audio arrives. */
	QSize sizeHint() const override { return {380, 138}; }

protected:
	void paintEvent(QPaintEvent *) override;

private:
	void followLevels(const QVector<float> &db);

	QImage m_img;       /* One pixel per bin across, one per device pixel down. */
	QString m_message;
	int m_bins = 0, m_firstBin = 0;
	float m_binHz = 1;
	/* Levels in dB. */
	float m_quiet = 0;     /* The quieter part of a row. */
	float m_band = 0;      /* Its loudest wide stretch. */
	float m_floor = 0;     /* Where the colours start. */
	bool m_haveFloor = false;
	int m_rows = 0;
};
