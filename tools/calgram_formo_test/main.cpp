// The #For_MO text editing, in a real text field, without building Telegram:
//   cd tools/calgram_formo_test && qmake && make && ./calgram_formo_test
#include "calgram/calgram_formo_text.h"

#include <QtGui/QTextCursor>
#include <QtWidgets/QApplication>
#include <QtWidgets/QTextEdit>
#include <cstdio>

using namespace Calgram;

static int failed = 0;
static void check(const char *name, const QString &got, const QString &want) {
	const auto ok = (got == want);
	failed += !ok;
	printf("%s %s\n", ok ? "ok  " : "FAIL", name);
	if (!ok) {
		printf("got:\n%s\nwant:\n%s\n", qPrintable(got), qPrintable(want));
	}
}
static void check(const char *name, bool ok) {
	check(name, ok ? "yes" : "no", "yes");
}

int main(int argc, char *argv[]) {
	qputenv("QT_QPA_PLATFORM", "offscreen");
	QApplication app(argc, argv);
	const auto lines = QStringList{ "Company: Acme", "Address:", "POC:", "Number: 8185551234", "Email:", "Notes:" };
	const auto form = lines.join('\n');
	const auto at = [](QTextEdit &e, int p) {
		auto c = e.textCursor();
		c.setPosition(p);
		e.setTextCursor(c);
	};

	check("typed letter by letter", ForMoTyped("3 printers\n#For_M", "3 printers\n#For_MO"));
	check("picked from the suggestions", ForMoTyped("#fo", "#For_MO "));
	check("other spellings", ForMoTyped("#form", "#formo") && ForMoTyped("#for-m", "#for-mo"));
	check("in a line", ForMoTyped("done #For_M", "done #For_MO"));
	check("only the tag pasted", ForMoTyped("", "#For_MO"));
	check("not a finished post", !ForMoTyped("", "#For_MO\nCompany: X"));
	check("not once it's there", !ForMoTyped("#For_MO", "#For_MO "));
	check("not another word", !HasForMoTag("#For_MOnday") && !HasForMoTag("x#For_MO") && !HasForMoTag("#format"));

	{
		QTextEdit e;
		e.setPlainText("3 printers, 8185551234\n#For_MO");
		at(e, e.toPlainText().size());
		const auto was = e.textCursor().position();
		AddForMoLines(&e, lines);
		check("under what's written", e.toPlainText(), "3 printers, 8185551234\n#For_MO\n" + form);
		check("the cursor stays", e.textCursor().position() == was);
		e.textCursor().insertText(" @John");
		check("typing goes on after the tag", e.toPlainText(), "3 printers, 8185551234\n#For_MO @John\n" + form);
		FillForMoBlanks(&e, { { "Company", "Other" }, { "Address", "1 A St" }, { "POC", "Al" } });
		check("only blanks are filled", e.toPlainText(), "3 printers, 8185551234\n#For_MO @John\nCompany: Acme\nAddress: 1 A St\nPOC: Al\nNumber: 8185551234\nEmail:\nNotes:");
		e.undo();
		check("one undo takes the filling back", e.toPlainText(), "3 printers, 8185551234\n#For_MO @John\n" + form);
	}
	{
		QTextEdit e;
		e.setPlainText("#For_MO\nThey are ready.");
		at(e, 7);
		AddForMoLines(&e, lines);
		check("what's after stays after", e.toPlainText(), "#For_MO\n" + form + "\nThey are ready.");
	}
	{
		QTextEdit e;
		e.setPlainText("They are ready #For_MO now");
		at(e, 3);
		AddForMoLines(&e, lines);
		check("in the middle of a line", e.toPlainText(), "They are ready #For_MO now\n" + form);
		check("a cursor elsewhere stays", e.textCursor().position() == 3);
	}
	{
		QTextEdit e;
		e.setPlainText("one");
		at(e, 3);
		e.textCursor().insertText(QString(QChar(QChar::LineSeparator)) + "#For_MO" + QChar(QChar::LineSeparator) + "two");
		AddForMoLines(&e, lines);
		check("line breaks inside a paragraph", e.toPlainText(), "one\n#For_MO\n" + form + "\ntwo");
	}
	{
		QTextEdit e;
		e.setPlainText("#For_MO\nCompany:\nAddress: \nPOC:");
		at(e, e.toPlainText().size());
		FillForMoBlanks(&e, { { "Company", "Acme" }, { "Address", "1 A St" }, { "POC", "Al" } });
		check("not the line being typed in", e.toPlainText(), "#For_MO\nCompany: Acme\nAddress: 1 A St\nPOC:");
	}
	check("blank format", BlankForMoLines("#For_MO").join('|'), "Company:|Address:|POC:|Number:|Email:|Notes:");
	check("without the lines it has", BlankForMoLines("company: X\n#For_MO\nPOC: Al").join('|'), "Address:|Number:|Email:|Notes:");
	printf(failed ? "%d FAILED\n" : "all passed\n", failed);
	return failed ? 1 : 0;
}
