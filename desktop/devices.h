/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QList>
#include <QString>

/** What is plugged in, for the lists in Settings. Each call may block briefly. */
namespace Devices {
struct Item {
	QString id;      /**< What the modem takes. */
	QString name;    /**< What the person recognises. */
};
struct Audio {
	QList<Item> inputs, outputs;
};

QList<Item> serialPorts();
/** Whether there is a serial port of this name. */
bool isPort(const QString &id);
/** A port typed by hand, as the modem takes it. */
QString typedPort(const QString &text);
/** Reads what `ardopb --list-devices` prints. */
Audio parseAudio(const QString &listing);
/** The same for Dire Wolf, which finds sound devices its own way. @p modem is the
 *  list above, and is only used on Windows. */
Audio forDirewolf(const Audio &modem);
/**
 * Whether Dire Wolf will find these. On Windows, it goes on with the computer's own sound
 * when it doesn't, so Post73 looks first. Elsewhere, it stops by itself, and this is true.
 */
bool direwolfFinds(const QString &in, const QString &out);
/** Reads /proc/asound/cards and /proc/asound/pcm. */
Audio parseAlsa(const QString &cards, const QString &pcm);
}
