/* SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
 * SPDX-License-Identifier: MIT */
#pragma once
#include <QString>
#include <QStringList>

#include "patclient.h"

/**
 * Folders the person makes, and Deleted. Each is a directory beside Pat's own
 * four in its mailbox. Pat reads, moves and deletes messages in any of them,
 * but lists only its four, so listing is done here.
 */
namespace MailFolders {
QStringList own(const QString &mailbox);
/** Why @p name can't be a folder, or empty. */
QString problem(const QString &mailbox, const QString &name);
/** What is in one directory, without the text of the messages. */
QList<MailMessage> read(const QString &dir);
/** One message file's header. An empty mid if it is not a message. */
MailMessage parseHeader(const QByteArray &header);
/** Moves everything from one directory to another, then removes the first. */
bool dissolve(const QString &dir, const QString &into);

/* Drafts are kept here, because Pat has no place for them. */
QList<MailMessage> drafts();
bool storeDrafts(const QList<MailMessage> &l);
}
