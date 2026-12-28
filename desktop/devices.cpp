/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "devices.h"

#include <QCollator>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <vector>

extern "C" {
#include "shell/serialports.h"
}

QList<Devices::Item> Devices::serialPorts()
{
	std::vector<ardop_serial_port> ports(64);
	ports.resize(ardop_serial_ports(ports.data(), ports.size()));
	QList<Item> all;
	for (const ardop_serial_port &p : ports)
		all.append({QString::fromUtf8(p.path), QString::fromUtf8(p.name)});
	QCollator order;
	order.setNumericMode(true);         /* COM9 before COM10. */
	std::sort(all.begin(), all.end(),
		  [&order](const Item &a, const Item &b) { return order.compare(a.id, b.id) < 0; });
	return all;
}

QString Devices::typedPort(const QString &text)
{
	const QString t = text.trimmed();
#ifdef Q_OS_WIN
	static const QRegularExpression com("^(?:\\\\\\\\\\.\\\\)?(?:COM)?\\s*(\\d+):?$", QRegularExpression::CaseInsensitiveOption);
	if (const auto m = com.match(t); m.hasMatch())
		return "COM" + m.captured(1);
#endif
	return t;
}

/* A device is its name at two spaces, then "id:" and other facts further in. */
Devices::Audio Devices::parseAudio(const QString &listing)
{
	Audio all;
	QList<Item> *list = nullptr;
	QString name;
	const QStringList lines = listing.split('\n');
	for (QString line : lines) {
		if (line.endsWith('\r'))
			line.chop(1);
		if (line == "Capture devices:")
			list = &all.inputs;
		else if (line == "Playback devices:")
			list = &all.outputs;
		else if (!list)
			continue;
		else if (line.startsWith("      id:"))
			list->append({line.mid(9).trimmed(), name});
		else if (line.startsWith("      "))
			continue;
		else if (line.startsWith("  ")) {
			name = line.mid(2);
			if (name.endsWith("  [default]"))
				name.chop(11);
		} else if (!line.isEmpty())
			list = nullptr;      /* The advice after the lists. */
	}
	return all;
}
