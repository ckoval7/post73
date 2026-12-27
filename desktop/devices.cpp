#include "devices.h"

#include <QStringList>

#include <vector>

extern "C" {
#include "shell/serialports.h"
}

QList<Devices::Item> Devices::serialPorts()
{
	std::vector<ardop_serial_port> ports(32);
	ports.resize(ardop_serial_ports(ports.data(), ports.size()));
	QList<Item> all;
	for (const ardop_serial_port &p : ports)
		all.append({QString::fromUtf8(p.path), QString::fromUtf8(p.name)});
	return all;
}

/* A device is its name at two spaces, then "id:" and "rate:" further in. */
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
		else if (line.startsWith("      rate:")) {
			if (!list->isEmpty())
				list->last().usable = !line.contains("cannot be used");
		} else if (line.startsWith("  ")) {
			name = line.mid(2);
			if (name.endsWith("  [default]"))
				name.chop(11);
		} else if (!line.isEmpty())
			list = nullptr;      /* The advice after the lists. */
	}
	return all;
}
