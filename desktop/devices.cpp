/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#include "devices.h"

#include <QCollator>
#include <QFile>
#include <QHash>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <vector>

#ifdef Q_OS_WIN
#include <windows.h>
#include <mmsystem.h>
#endif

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

bool Devices::isPort(const QString &id)
{
#ifdef Q_OS_WIN
	const QList<Item> all = serialPorts();
	return std::any_of(all.begin(), all.end(), [&id](const Item &i) { return i.id.compare(id, Qt::CaseInsensitive) == 0; });
#else
	return QFile::exists(id);            /* It may be a link the list does not have. */
#endif
}

Devices::Audio Devices::forDirewolf(const Audio &modem)
{
#ifdef Q_OS_WIN
	/* It looks for a part of the name, in a list where names end after 31 letters. */
	Audio all = modem;
	for (QList<Item> *l : {&all.inputs, &all.outputs})
		for (Item &i : *l)
			i.id = i.name.left(31);
	return all;
#else
	Q_UNUSED(modem);
	const auto read = [](const char *name) {
		QFile f(name);
		return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
	};
	return parseAlsa(read("/proc/asound/cards"), read("/proc/asound/pcm"));
#endif
}

bool Devices::direwolfFinds(const QString &in, const QString &out)
{
#ifdef Q_OS_WIN
	bool heard = false, sent = false;
	for (UINT i = 0; i < waveInGetNumDevs(); i++)
		if (WAVEINCAPSW c; waveInGetDevCapsW(i, &c, sizeof c) == MMSYSERR_NOERROR)
			heard |= QString::fromWCharArray(c.szPname).contains(in);
	for (UINT i = 0; i < waveOutGetNumDevs(); i++)
		if (WAVEOUTCAPSW c; waveOutGetDevCapsW(i, &c, sizeof c) == MMSYSERR_NOERROR)
			sent |= QString::fromWCharArray(c.szPname).contains(out);
	return heard && sent;
#else
	Q_UNUSED(in);
	Q_UNUSED(out);
	return true;
#endif
}

/* By name and not by number, because numbers change when something else is plugged in. */
Devices::Audio Devices::parseAlsa(const QString &cards, const QString &pcm)
{
	static const QRegularExpression card("^\\s*(\\d+) \\[(\\S+)\\s*\\]: .*? - (.*)$", QRegularExpression::MultilineOption);
	static const QRegularExpression device("^(\\d+)-(\\d+): ([^:]*) :");
	struct Card { QString id, name; };
	QHash<int, Card> byNumber;
	for (auto it = card.globalMatch(cards); it.hasNext();) {
		const auto m = it.next();
		byNumber[m.captured(1).toInt()] = {m.captured(2), m.captured(3).trimmed()};
	}
	Audio all;
	const QStringList lines = pcm.split('\n');
	for (const QString &line : lines) {
		const auto m = device.match(line);
		if (!m.hasMatch() || !byNumber.contains(m.captured(1).toInt()))
			continue;
		const Card c = byNumber[m.captured(1).toInt()];
		const int n = m.captured(2).toInt();
		const Item i {QStringLiteral("plughw:CARD=%1,DEV=%2").arg(c.id).arg(n),
			      n == 0 ? c.name : QStringLiteral("%1, %2").arg(c.name, m.captured(3).trimmed())};
		if (line.contains(": capture"))
			all.inputs << i;
		if (line.contains(": playback"))
			all.outputs << i;
	}
	for (QList<Item> *l : {&all.inputs, &all.outputs})
		*l << Item {"default", "The computer's default sound device"};
	return all;
}
