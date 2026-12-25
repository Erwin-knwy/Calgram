/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#include "calgram/calgram_formo_text.h"

#include <QtCore/QRegularExpression>
#include <QtGui/QTextBlock>
#include <QtGui/QTextCursor>
#include <QtGui/QTextDocument>
#include <QtWidgets/QTextEdit>

#include <utility>
#include <vector>

namespace Calgram {
namespace {

[[nodiscard]] QRegularExpressionMatch FindTag(const QString &text) {
	static const auto tag = QRegularExpression(
		QStringLiteral("(?:^|\\s)(#for[_-]?mo)(?!\\w)"),
		QRegularExpression::CaseInsensitiveOption);
	return tag.match(text);
}

struct Line {
	int start = 0; // In the document.
	QString text;
};

// The field has a line break inside a paragraph, too.
[[nodiscard]] std::vector<Line> Lines(QTextDocument *document) {
	auto result = std::vector<Line>();
	for (auto block = document->begin()
		; block.isValid()
		; block = block.next()) {
		auto start = block.position();
		const auto parts = block.text().split(QChar(QChar::LineSeparator));
		for (const auto &part : parts) {
			result.push_back({ start, part });
			start += int(part.size()) + 1;
		}
	}
	return result;
}

} // namespace

bool HasForMoTag(const QString &text) {
	return FindTag(text).hasMatch();
}

bool ForMoTyped(const QString &before, const QString &now) {
	const auto match = FindTag(now);
	if (!match.hasMatch() || HasForMoTag(before)) {
		return false;
	}
	return before.startsWith(now.left(int(match.capturedStart(1)) + 1))
		|| (now.trimmed() == match.captured(1));
}

void AddForMoLines(QTextEdit *edit, const QStringList &lines) {
	if (lines.isEmpty()) {
		return;
	}
	for (const auto &line : Lines(edit->document())) {
		const auto match = FindTag(line.text);
		if (!match.hasMatch()) {
			continue;
		}
		const auto end = line.start + int(line.text.size());
		const auto atEnd = !edit->textCursor().hasSelection()
			&& (edit->textCursor().position() == end);
		auto cursor = QTextCursor(edit->document());
		// The look of the tag, not of a link the line may end with.
		cursor.setPosition(line.start + int(match.capturedStart(1)) + 1);
		const auto format = cursor.charFormat();
		cursor.setPosition(end);
		cursor.insertText(
			QChar('\n') + lines.join(QChar('\n')),
			format);
		if (atEnd) { // Qt moves a cursor that is where the text goes in.
			auto back = edit->textCursor();
			back.setPosition(end);
			edit->setTextCursor(back);
		}
		return;
	}
}

void FillForMoBlanks(QTextEdit *edit, const QMap<QString, QString> &values) {
	const auto current = edit->textCursor().position();
	auto fill = std::vector<std::pair<int, QString>>();
	for (const auto &line : Lines(edit->document())) {
		const auto end = line.start + int(line.text.size());
		const auto trimmed = line.text.trimmed();
		if (!trimmed.endsWith(QChar(':'))
			|| (current >= line.start && current <= end)) {
			continue;
		}
		const auto value = values.value(trimmed.left(trimmed.size() - 1));
		if (!value.isEmpty()) {
			const auto space = line.text.endsWith(QChar(' '));
			fill.push_back({ end, (space ? QString() : QStringLiteral(" ")) + value });
		}
	}
	if (fill.empty()) {
		return;
	}
	auto cursor = QTextCursor(edit->document());
	cursor.beginEditBlock();
	for (auto i = fill.rbegin(); i != fill.rend(); ++i) {
		cursor.setPosition(i->first);
		cursor.insertText(i->second);
	}
	cursor.endEditBlock();
}

QStringList BlankForMoLines(const QString &text) {
	auto result = QStringList();
	for (const auto &label : {
		QStringLiteral("Company:"),
		QStringLiteral("Address:"),
		QStringLiteral("POC:"),
		QStringLiteral("Number:"),
		QStringLiteral("Email:"),
		QStringLiteral("Notes:"),
	}) {
		const auto line = QRegularExpression(
			QStringLiteral("^\\s*") + label,
			QRegularExpression::CaseInsensitiveOption
				| QRegularExpression::MultilineOption);
		if (!line.match(text).hasMatch()) {
			result.push_back(label);
		}
	}
	return result;
}

} // namespace Calgram
