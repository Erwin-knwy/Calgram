/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#include "calgram/calgram_formo.h"

#include "base/call_delayed.h"
#include "calgram/calgram_compose.h"
#include "calgram/calgram_crm.h"
#include "calgram/calgram_formo_text.h"
#include "history/history.h"
#include "main/main_session.h"
#include "ui/widgets/fields/input_field.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtWidgets/QTextEdit>

namespace Calgram {
namespace {

// Then the format comes blank, and is filled in when the CRM answers.
constexpr auto kAnswerWait = crl::time(1500);

class Filler final {
public:
	Filler(
		not_null<Ui::InputField*> field,
		Fn<History*()> history,
		Fn<MsgId()> replyTo);

private:
	void changed();
	void ask(not_null<History*> history);
	void answered(const QStringList &lines, const QJsonObject &fields);
	[[nodiscard]] QString text() const;

	const not_null<Ui::InputField*> _field;
	const Fn<History*()> _history;
	const Fn<MsgId()> _replyTo;
	QString _was;
	std::vector<QString> _numbers; // The ones the CRM was asked about.
	int _request = 0;
	bool _active = false; // The tag was typed in this message.
	bool _waiting = false; // The lines aren't there yet.

};

Filler::Filler(
	not_null<Ui::InputField*> field,
	Fn<History*()> history,
	Fn<MsgId()> replyTo)
: _field(field)
, _history(std::move(history))
, _replyTo(std::move(replyTo)) {
	_field->changes() | rpl::on_next([=] {
		changed();
	}, _field->lifetime());
}

QString Filler::text() const {
	return _field->getLastText();
}

void Filler::changed() {
	const auto now = text();
	const auto before = std::exchange(_was, now);
	const auto history = _history();
	if (!history || !IsOfficePeer(history->peer) || !HasForMoTag(now)) {
		// Sent, deleted or another chat: a late answer isn't for this text.
		++_request;
		_active = _waiting = false;
		return;
	}
	if (ForMoTyped(before, now)) {
		_active = _waiting = true;
		_numbers = FindPhoneNumbers(now);
		ask(history);
	} else if (_active && !_waiting) {
		auto numbers = FindPhoneNumbers(now);
		if (_numbers != numbers) {
			_numbers = std::move(numbers);
			if (!_numbers.empty()) {
				ask(history);
			}
		}
	}
}

void Filler::ask(not_null<History*> history) {
	const auto request = ++_request;
	auto body = QJsonObject{ { u"text"_q, text() } };
	if (const auto reply = _replyTo()) {
		body.insert(u"reply_to"_q, QJsonValue(qint64(reply.bare)));
	}
	CrmRequest(
		&history->session(),
		u"/api/calgram/for-mo"_q,
		QJsonDocument(body).toJson(QJsonDocument::Compact),
		crl::guard(_field.get(), [=](int status, QJsonDocument json) {
			if (request != _request) {
				return;
			}
			auto lines = QStringList();
			const auto list = json.object().value(u"lines"_q).toArray();
			for (const auto &line : list) {
				lines.push_back(line.toString());
			}
			answered(
				(status == 200) ? lines : BlankForMoLines(text()),
				json.object().value(u"fields"_q).toObject());
		}));
	if (_waiting) {
		base::call_delayed(kAnswerWait, _field.get(), [=] {
			if (request == _request && _waiting) {
				answered(BlankForMoLines(text()), {});
			}
		});
	}
}

void Filler::answered(const QStringList &lines, const QJsonObject &fields) {
	const auto edit = _field->rawTextEdit();
	const auto same = (FindPhoneNumbers(text()) == _numbers);
	if (_waiting) {
		AddForMoLines(edit, lines);
		_waiting = false;
	}
	auto values = QMap<QString, QString>();
	for (auto i = fields.begin(); i != fields.end(); ++i) {
		values.insert(i.key(), i.value().toString());
	}
	const auto asked = base::take(_active); // Our own change asks nothing.
	FillForMoBlanks(edit, values);
	_active = asked;
	if (same) {
		_numbers = FindPhoneNumbers(text());
	} else if (const auto history = _history()) {
		// A number was typed meanwhile.
		_numbers = FindPhoneNumbers(text());
		ask(history);
	}
}

} // namespace

void FillForMo(
		not_null<Ui::InputField*> field,
		Fn<History*()> history,
		Fn<MsgId()> replyTo) {
	field->lifetime().make_state<Filler>(
		field,
		std::move(history),
		std::move(replyTo));
}

} // namespace Calgram
