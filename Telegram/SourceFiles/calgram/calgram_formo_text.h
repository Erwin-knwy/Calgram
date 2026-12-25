/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#pragma once

#include <QtCore/QMap>
#include <QtCore/QString>
#include <QtCore/QStringList>

class QTextEdit;

// The text editing behind "#For_MO" in the message field (calgram_formo.h).
// Only Qt, so it can be tested without building Telegram.
namespace Calgram {

[[nodiscard]] bool HasForMoTag(const QString &text);

// The tag was just typed, or picked from the suggestions: a finished post
// that is pasted, edited or comes back as a draft isn't touched.
[[nodiscard]] bool ForMoTyped(const QString &before, const QString &now);

// Puts the lines under the line with the tag. What's written before and
// after stays, and so does the cursor.
void AddForMoLines(QTextEdit *edit, const QStringList &lines);

// "Company:" with nothing after it gets its value, except on the line the
// cursor is on.
void FillForMoBlanks(QTextEdit *edit, const QMap<QString, QString> &values);

// The format with nothing filled in, without the lines the text has.
[[nodiscard]] QStringList BlankForMoLines(const QString &text);

} // namespace Calgram
