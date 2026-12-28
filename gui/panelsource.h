/* SPDX-License-Identifier: MIT */
#ifndef ARDOP_GUI_PANELSOURCE_H_
#define ARDOP_GUI_PANELSOURCE_H_

#include <QByteArray>
#include <QObject>
#include <QString>

#include "telemetrytypes.h"

/**
 * @file panelsource.h
 * @brief What a telemetry display needs, from wherever it comes.
 */
class PanelSource : public QObject {
	Q_OBJECT

public:
	explicit PanelSource(QObject *parent = nullptr) : QObject(parent) {}

	/** @brief Spectrum geometry, for the waterfall's frequency axis. */
	virtual int bins() const = 0;
	virtual int firstBin() const = 0;
	virtual float binHz() const = 0;

	/** @brief Whether commanding the modem is possible from this source. */
	virtual bool canCommand() const = 0;

signals:
	void spectrum(const SpectrumRow &row);
	void constellation(const ConstellationFrame &frame);
	void audioLevel(float rms, float peak);
	void status(const LinkStatus &st);
	/* Not of the five: only a telemetry stream has these so far. */
	void frame(const FrameRecord &f);
	void heard(const HeardFrame &f);
	void connectionChanged(bool up, const QString &detail);
};

#endif /* ARDOP_GUI_PANELSOURCE_H_ */
