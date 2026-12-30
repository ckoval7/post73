/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
/* A signal has to stand out from the noise whatever the receive filter. */
#include <QApplication>
#include <cmath>
#include <cstdio>

#include "waterfall.h"

namespace {
constexpr int kBins = 206;
constexpr int kSignal = 100;     /* The middle of the signal, 8 bins wide. */

struct Shades {
	int outside;
	int noise;
	int signal;
};

/* Power of one bin of noise: exponential, as in a real spectrum, from evenly
 * spread steps so that every run draws the same picture. */
double scatter(int n)
{
	const double u = std::fmod(n * 0.6180339887, 1.0);
	return -std::log(1.0 - u);
}

/* Mean brightness beside the filter, of the noise in it and of a signal 20 dB
 * above that noise, with the filter `width` bins wide and `beside` dB outside. */
Shades shades(int width, double beside)
{
	Waterfall w;
	w.resize(kBins, 138);
	w.setGeometryOf(kBins, 0, 3000.0f / kBins);     /* One pixel to a bin. */
	const int lo = kSignal - width / 2;
	const int hi = kSignal + width / 2;
	for (int row = 0; row < 400; row++) {
		SpectrumRow r;
		for (int i = 0; i < kBins; i++) {
			double db = i >= lo && i < hi ? 93 : beside;
			if (row >= 340 && std::abs(i - kSignal) < 4)
				db += 20;
			r.mag.append(float(std::pow(10, db / 10) * scatter(row * kBins + i)));
		}
		w.addRow(r);
	}
	const QImage shot = w.grab().toImage();
	auto mean = [&](int from, int to) {
		int sum = 0;
		for (int y = 5; y < 50; y++)
			for (int x = from; x < to; x++)
				sum += qGray(shot.pixel(x, y));
		return sum / (45 * (to - from));
	};
	return {lo > 14 ? mean(4, lo - 8) : 0, mean(lo + 2, kSignal - 7),
		mean(kSignal - 2, kSignal + 2)};
}
}

int main(int argc, char **argv)
{
	QApplication app(argc, argv);
	int failed = 0;
	/* Digital silence beside the filter (13 dB is 16-bit rounding), then the
	 * noise of a sound card. */
	for (double beside : {13.0, 50.0}) {
		for (int width : {200, 130, 43, 22}) {
			const Shades s = shades(width, beside);
			const bool ok = s.signal > s.noise + 50 && s.noise < 130 && s.outside < s.noise;
			std::printf("%s: filter %d bins, %.0f dB beside: outside %d, noise %d, signal %d\n",
				    ok ? "ok" : "FAILED", width, beside, s.outside, s.noise, s.signal);
			if (!ok)
				failed++;
		}
	}
	return failed != 0;
}
