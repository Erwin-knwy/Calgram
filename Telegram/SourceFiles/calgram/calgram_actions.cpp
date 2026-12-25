/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#include "calgram/calgram_actions.h"

#include "calgram/calgram_compose.h"
#include "calgram/calgram_crm.h"
#include "calgram/calgram_leads.h"
#include "calgram/calgram_panel.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "settings/settings_common.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/generic_box.h"
#include "ui/toast/toast.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_chat.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QUrl>

namespace Calgram {
namespace {

constexpr auto kQuickResults = 8;
constexpr auto kMaxScripts = 20;
constexpr auto kOfferTime = crl::time(12 * 1000);
constexpr auto kReloadAfter = crl::time(3600 * 1000);

using Controller = not_null<Window::SessionController*>;

struct Status {
	const char *key;
	const char *label;
};

// The CRM's LEAD_STATUS_LABELS, in its order.
constexpr auto kStatuses = std::array<Status, 22>{ {
	{ "pending", "Pending" },
	{ "pickup_done", "Pick-up Done" },
	{ "potential", "Potential" },
	{ "interested", "Interested" },
	{ "emailed", "Emailed" },
	{ "texted", "Texted" },
	{ "follow_up_scheduled", "Follow-up Scheduled" },
	{ "callback", "Callback" },
	{ "decision_maker_unavailable", "Decision Maker Not Available" },
	{ "voicemail", "Voicemail" },
	{ "full_mailbox", "Full Mailbox" },
	{ "not_now", "Not Now" },
	{ "no_answer", "No Answer" },
	{ "not_interested", "Not Interested" },
	{ "hung_up", "Hung up" },
	{ "busy", "Busy" },
	{ "fax_line", "Fax Line" },
	{ "forbidden", "Forbidden (Carrier Error)" },
	{ "out_of_service", "Out of Service" },
	{ "wrong_number", "Wrong Number" },
	{ "dnc", "DNC" },
	{ "others", "Others" },
} };

[[nodiscard]] QString StatusLabel(const QString &key) {
	for (const auto &status : kStatuses) {
		if (key == QLatin1String(status.key)) {
			return QString::fromLatin1(status.label);
		}
	}
	return key;
}

// What the menus offer, loaded in the background.
struct Choices {
	std::vector<QString> results = {
		u"no_answer"_q,
		u"voicemail"_q,
		u"callback"_q,
		u"interested"_q,
		u"not_interested"_q,
		u"busy"_q,
		u"emailed"_q,
		u"follow_up_scheduled"_q,
	};
	std::vector<QString> email = { u"general"_q };
	std::vector<QString> text = { u"voicemail"_q };
	crl::time loadedAt = 0;
};

[[nodiscard]] Choices &ChoicesFor(not_null<Main::Session*> session) {
	static auto All = base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<Choices>>();
	auto i = All.find(session);
	if (i == end(All)) {
		i = All.emplace(session, std::make_unique<Choices>()).first;
		session->lifetime().add([=] { All.remove(session); });
	}
	return *i->second;
}

void AddScripts(
		std::vector<QString> &to,
		const QJsonDocument &json,
		const QString &field) {
	for (const auto &value : json.object().value(u"scripts"_q).toArray()) {
		auto tag = value.toObject().value(field).toString().trimmed();
		if (tag.startsWith('#')) {
			tag = tag.mid(1);
		}
		if (!tag.isEmpty() && !ranges::contains(to, tag)) {
			to.push_back(tag);
		}
	}
}

void LoadChoices(not_null<Main::Session*> session) {
	auto &choices = ChoicesFor(session);
	if (choices.loadedAt && crl::now() - choices.loadedAt < kReloadAfter) {
		return;
	}
	choices.loadedAt = crl::now();

	// The results this agent logs most come first, as on the call screen.
	CrmRequest(session, u"/api/me/call-results"_q, {}, crl::guard(session, [=](
			int status,
			QJsonDocument json) {
		if (status != 200) {
			return;
		}
		const auto usage = json.object().value(u"usage"_q).toObject();
		auto used = std::vector<std::pair<int, QString>>();
		for (auto i = usage.begin(); i != usage.end(); ++i) {
			if (i.value().toInt() > 0 && i.key() != u"dnc"_q) {
				used.emplace_back(-i.value().toInt(), i.key());
			}
		}
		ranges::sort(used);
		auto list = std::vector<QString>();
		for (const auto &[count, key] : used) {
			list.push_back(key);
		}
		auto &now = ChoicesFor(session).results;
		for (const auto &key : now) {
			if (!ranges::contains(list, key)) {
				list.push_back(key);
			}
		}
		if (int(list.size()) > kQuickResults) {
			list.resize(kQuickResults);
		}
		now = std::move(list);
	}));

	// #text scripts are the CRM's tags that aren't #email scripts.
	CrmRequest(session, u"/api/agent/scripts"_q, {}, crl::guard(session, [=](
			int status,
			QJsonDocument company) {
		if (status != 200) {
			return;
		}
		CrmRequest(
			session,
			u"/api/agent/private-scripts?status=approved"_q,
			{},
			crl::guard(session, [=](int, QJsonDocument own) {
				auto email = std::vector<QString>{ u"general"_q };
				AddScripts(email, company, u"name"_q);
				AddScripts(email, own, u"tag"_q);
				ChoicesFor(session).email = email;
				CrmRequest(
					session,
					u"/api/calgram/script-tags"_q,
					{},
					crl::guard(session, [=](int status, QJsonDocument all) {
						if (status != 200) {
							return;
						}
						auto tags = std::vector<QString>();
						auto text = std::vector<QString>();
						AddScripts(tags, all, u"tag"_q);
						for (const auto &tag : tags) {
							if (!ranges::contains(email, tag)) {
								text.push_back(tag);
							}
						}
						ChoicesFor(session).text = std::move(text);
					}));
			}));
	}));
}

struct ThreadLead {
	int64 id = 0; // 0 if the user can't open it.
	QString number;
	QString business;
	QString owner;
	bool mine = false;
};

void ChooseLeadBox(
		not_null<Ui::GenericBox*> box,
		std::vector<ThreadLead> leads,
		Fn<void(ThreadLead)> done) {
	box->setTitle(u"Which lead?"_q);
	box->setWidth(st::boxWideWidth);
	for (const auto &lead : leads) {
		box->verticalLayout()->add(object_ptr<Ui::SettingsButton>(
			box,
			rpl::single(lead.business + u", "_q + lead.number)
		))->setClickedCallback([=] {
			const auto chosen = done;
			const auto value = lead;
			box->closeBox();
			chosen(value);
		});
	}
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

// A discussion can be about several leads: asks the CRM which, and the
// user when more than one fits, so nothing is ever saved on a wrong one.
void WithLead(
		Controller controller,
		MsgId messageId,
		Fn<bool(const ThreadLead&)> fits,
		const QString &none,
		Fn<void(ThreadLead)> done) {
	CrmRequest(
		&controller->session(),
		u"/api/calgram/thread/%1"_q.arg(messageId.bare),
		{},
		crl::guard(controller, [=](int status, QJsonDocument json) {
			if (status != 200) {
				controller->showToast(CrmError(status, json));
				return;
			}
			auto list = std::vector<ThreadLead>();
			const auto leads = json.object().value(u"leads"_q).toArray();
			for (const auto &value : leads) {
				const auto object = value.toObject();
				const auto lead = ThreadLead{
					.id = int64(object.value(u"id"_q).toDouble()),
					.number = object.value(u"number"_q).toString(),
					.business = object.value(u"business_name"_q).toString(),
					.owner = object.value(u"owner"_q).toString(),
					.mine = object.value(u"mine"_q).toBool(),
				};
				if (fits(lead)) {
					list.push_back(lead);
				}
			}
			if (list.empty()) {
				controller->showToast(none);
			} else if (list.size() == 1) {
				done(list.front());
			} else {
				controller->show(Box(ChooseLeadBox, list, done));
			}
		}));
}

void WithMyLead(
		Controller controller,
		MsgId messageId,
		Fn<void(ThreadLead)> done) {
	WithLead(controller, messageId, [](const ThreadLead &lead) {
		return lead.mine && lead.id;
	}, u"This isn't about one of your leads."_q, std::move(done));
}

void Refresh(Controller controller, MsgId messageId) {
	if (const auto item = controller->session().data().message(
			OfficePeerId(),
			messageId)) {
		RefreshLead(item);
	}
}

struct SaveArgs {
	QString title;
	QString button;
	QString note;
	QString notePlaceholder;
	bool needDate = false;
	Fn<void(
		QString note,
		QString date,
		Fn<void(int, QJsonDocument)> done)> save;
	Fn<void(QJsonObject)> saved;
};

// A note, and a date for a follow-up. Stays open when the CRM refuses.
void SaveBox(not_null<Ui::GenericBox*> box, SaveArgs args) {
	struct State {
		bool saving = false;
	};
	const auto state = box->lifetime().make_state<State>();
	box->setTitle(args.title);
	box->setWidth(st::boxWideWidth);
	const auto date = args.needDate
		? box->addRow(object_ptr<Ui::InputField>(
			box,
			st::defaultInputField,
			rpl::single(u"When? tomorrow at 10, in 3 days, Dec 12"_q)))
		: nullptr;
	const auto note = box->addRow(object_ptr<Ui::InputField>(
		box,
		st::defaultInputField,
		Ui::InputField::Mode::MultiLine,
		rpl::single(args.notePlaceholder),
		args.note));
	const auto error = box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		QString(),
		st::boxLabel));
	box->setFocusCallback([=] {
		(date ? date : note)->setFocusFast();
	});
	const auto submit = [=] {
		const auto when = date ? date->getLastText().trimmed() : QString();
		if (state->saving) {
			return; // A double Enter must not save twice.
		} else if (date && when.isEmpty()) {
			date->showError();
			return;
		}
		state->saving = true;
		args.save(
			note->getLastText().trimmed(),
			when,
			crl::guard(box.get(), [=](int status, QJsonDocument json) {
				state->saving = false;
				if (status == 200) {
					const auto saved = args.saved;
					box->closeBox();
					saved(json.object());
				} else {
					error->setText(CrmError(status, json));
				}
			}));
	};
	for (const auto field : { date, note }) {
		if (field) {
			field->submits(
			) | rpl::on_next([=](Qt::KeyboardModifiers) {
				submit();
			}, field->lifetime());
		}
	}
	box->addButton(rpl::single(args.button), submit);
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

void PostLead(
		Controller controller,
		int64 leadId,
		const QString &action,
		const QJsonObject &body,
		Fn<void(int, QJsonDocument)> done) {
	CrmRequest(
		&controller->session(),
		u"/api/leads/%1/%2"_q.arg(leadId).arg(action),
		QJsonDocument(body).toJson(QJsonDocument::Compact),
		std::move(done));
}

void LogCall(
		Controller controller,
		MsgId messageId,
		const ThreadLead &lead,
		const QString &result,
		bool withNote) {
	const auto label = StatusLabel(result);
	const auto saved = [=](QJsonObject) {
		controller->showToast(
			u"%1 logged on %2."_q.arg(label, lead.business));
		Refresh(controller, messageId);
	};
	const auto save = [=](
			QString note,
			QString date,
			Fn<void(int, QJsonDocument)> done) {
		auto body = QJsonObject{ { u"call_result"_q, result } };
		if (!note.isEmpty()) {
			body.insert(u"note"_q, note);
		}
		if (!date.isEmpty()) {
			body.insert(u"followup_text"_q, date);
		}
		PostLead(controller, lead.id, u"call-log"_q, body, done);
	};
	const auto needDate = (result == u"follow_up_scheduled"_q);
	if (!withNote && !needDate) {
		save({}, {}, crl::guard(controller, [=](
				int status,
				QJsonDocument json) {
			if (status == 200) {
				saved(json.object());
			} else {
				controller->showToast(CrmError(status, json));
			}
		}));
		return;
	}
	controller->show(Box(SaveBox, SaveArgs{
		.title = u"%1: %2"_q.arg(label, lead.business),
		.button = u"Log the call"_q,
		.notePlaceholder = u"Note about this call"_q,
		.needDate = needDate,
		.save = save,
		.saved = crl::guard(controller, saved),
	}));
}

// The CRM replaces the note, emailed, texted and decision maker with what
// a status save sends, so the lead's current ones are sent back with it.
// An empty status saves only the note.
void EditLead(
		Controller controller,
		MsgId messageId,
		const ThreadLead &lead,
		const QString &status) {
	CrmRequest(
		&controller->session(),
		u"/api/leads/%1"_q.arg(lead.id),
		{},
		crl::guard(controller, [=](int code, QJsonDocument json) {
			const auto now = json.object();
			if (code != 200 || now.isEmpty()) {
				controller->showToast(CrmError(code, json));
				return;
			}
			const auto label = StatusLabel(status);
			controller->show(Box(SaveBox, SaveArgs{
				.title = (status.isEmpty()
					? lead.business
					: u"%1: %2"_q.arg(label, lead.business)),
				.button = (status.isEmpty()
					? u"Save note"_q
					: u"Change status"_q),
				.note = now.value(u"status_note"_q).toString(),
				.notePlaceholder = u"The lead's note"_q,
				.needDate = (status == u"follow_up_scheduled"_q),
				.save = [=](
						QString note,
						QString date,
						Fn<void(int, QJsonDocument)> done) {
					auto body = QJsonObject{ { u"note"_q, note } };
					for (const auto &key : {
						u"emailed_addresses"_q,
						u"texted_numbers"_q,
						u"decision_maker_name"_q,
						u"decision_maker_role"_q,
					}) {
						body.insert(key, now.value(key));
					}
					if (!status.isEmpty()) {
						body.insert(u"status"_q, status);
					}
					if (!date.isEmpty()) {
						body.insert(u"followup_text"_q, date);
					}
					PostLead(controller, lead.id, u"apply"_q, body, done);
				},
				.saved = crl::guard(controller, [=](QJsonObject) {
					controller->showToast(status.isEmpty()
						? u"Note saved on %1."_q.arg(lead.business)
						: u"%1 is now %2."_q.arg(lead.business, label));
					Refresh(controller, messageId);
				}),
			}));
		}));
}

void ChangeStatus(
		Controller controller,
		MsgId messageId,
		const ThreadLead &lead,
		const QString &status) {
	if (status != u"dnc"_q) {
		EditLead(controller, messageId, lead, status);
		return;
	}
	controller->show(Ui::MakeConfirmBox({
		.text = u"Put %1 on the Do Not Call list? Every number it has is blocked for the whole office and the lead leaves your lists. This can't be undone here."_q.arg(lead.business),
		.confirmed = [=](Fn<void()> close) {
			close();
			EditLead(controller, messageId, lead, status);
		},
		.confirmText = u"Do not call"_q,
	}));
}

void ReceivedCall(Controller controller, MsgId messageId) {
	WithLead(controller, messageId, [](const ThreadLead &lead) {
		return !lead.mine && !lead.owner.isEmpty() && lead.owner != u"Pool"_q;
	}, u"No colleague has this lead."_q, [=](ThreadLead lead) {
		PrefillReply(
			controller,
			controller->session().data().history(OfficePeerId()),
			messageId,
			u"#ReceivedCall for %1\n%2\n%3\n"_q.arg(
				lead.owner,
				lead.business,
				lead.number));
	});
}

void EmailRequest(
		Controller controller,
		MsgId messageId,
		const QString &postEmail,
		int64 leadId,
		const QString &script) {
	const auto type = [=](const QString &email, const QString &contact) {
		const auto first = contact.simplified().split(' ').value(0);
		PrefillReply(
			controller,
			controller->session().data().history(OfficePeerId()),
			messageId,
			u"#email #%1\n\n%2\n%3"_q.arg(
				script,
				email,
				first.isEmpty() ? u"Hello,"_q : u"Dear %1,"_q.arg(first)));
	};
	if (!leadId) {
		if (postEmail.isEmpty()) {
			controller->showToast(u"No email address in this post."_q);
		} else {
			type(postEmail, QString());
		}
		return;
	}
	CrmRequest(
		&controller->session(),
		u"/api/leads/%1"_q.arg(leadId),
		{},
		crl::guard(controller, [=](int status, QJsonDocument json) {
			const auto lead = json.object();
			static const auto split = QRegularExpression(u"[\\s,;]+"_q);
			const auto saved = (status == 200)
				? lead.value(u"email"_q).toString().trimmed().split(
					split).value(0)
				: QString();
			const auto email = postEmail.isEmpty() ? saved : postEmail;
			if (email.isEmpty()) {
				controller->showToast(
					u"No email address in this post or on the lead."_q);
			} else {
				// The contact's name goes only with the contact's address.
				const auto same = !email.compare(saved, Qt::CaseInsensitive);
				type(email, same
					? lead.value(u"contact_name"_q).toString()
					: QString());
			}
		}));
}

void TextRequest(
		Controller controller,
		MsgId messageId,
		const QString &postNumber,
		const QString &script) {
	const auto type = [=](const QString &number) {
		PrefillReply(
			controller,
			controller->session().data().history(OfficePeerId()),
			messageId,
			u"#text %1 #%2"_q.arg(number, script));
	};
	if (!postNumber.isEmpty()) {
		type(postNumber);
		return;
	}
	WithMyLead(controller, messageId, [=](ThreadLead lead) {
		type(lead.number);
	});
}

// The CRM fills in the lead's details, or only the post's own number and
// email when it isn't about a lead this user can open.
void ForMo(
		Controller controller,
		MsgId messageId,
		int64 leadId,
		const QString &number,
		const QString &email) {
	const auto encoded = [](const QString &value) {
		return QString::fromLatin1(QUrl::toPercentEncoding(value));
	};
	CrmRequest(
		&controller->session(),
		(leadId
			? u"/api/calgram/for-mo?lead=%1"_q.arg(leadId)
			: u"/api/calgram/for-mo?number=%1&email=%2"_q.arg(
				encoded(number),
				encoded(email))),
		{},
		crl::guard(controller, [=](int status, QJsonDocument json) {
			const auto text = json.object().value(u"text"_q).toString();
			if (status != 200 || text.isEmpty()) {
				controller->showToast(CrmError(status, json));
				return;
			}
			PrefillReply(
				controller,
				controller->session().data().history(OfficePeerId()),
				messageId,
				text);
		}));
}

// John's "Thu 12th - 10 to 2": what the agent answers "Confirmed" to.
[[nodiscard]] QString OfferedWindow(const QString &text) {
	static const auto window = QRegularExpression(
		u"\\b\\d{1,2}(:\\d{2})?\\s*(am|pm)?\\s*(-|to|\\x{2013})\\s*\\d{1,2}(:\\d{2})?\\s*(am|pm)?\\b"_q,
		QRegularExpression::CaseInsensitiveOption);
	static const auto day = QRegularExpression(
		u"\\b(mon|tue|wed|thu|fri|sat|sun|today|tomorrow|\\d{1,2}(st|nd|rd|th))"_q,
		QRegularExpression::CaseInsensitiveOption);
	if (text.size() > 160) {
		return QString();
	}
	for (const auto &line : text.split('\n')) {
		if (window.match(line).hasMatch() && day.match(line).hasMatch()) {
			return line.simplified();
		}
	}
	return QString();
}

[[nodiscard]] std::unique_ptr<Ui::PopupMenu> Submenu(
		not_null<Ui::PopupMenu*> menu) {
	return std::make_unique<Ui::PopupMenu>(menu, st::popupMenuWithIcons);
}

// Every result but Do Not Call, which asks its own question.
void OtherResultBox(
		not_null<Ui::GenericBox*> box,
		const QString &business,
		Fn<void(QString)> done) {
	box->setTitle(u"Log a call: "_q + business);
	box->setWidth(st::boxWideWidth);
	for (const auto &status : kStatuses) {
		const auto key = QString::fromLatin1(status.key);
		if (key == u"dnc"_q) {
			continue;
		}
		box->verticalLayout()->add(object_ptr<Ui::SettingsButton>(
			box,
			rpl::single(QString::fromLatin1(status.label))
		))->setClickedCallback([=] {
			const auto chosen = done;
			box->closeBox();
			chosen(key);
		});
	}
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

void FollowUpsBox(
		not_null<Ui::GenericBox*> box,
		Controller controller,
		QJsonArray list) {
	box->setTitle(u"Follow-ups due"_q);
	box->setWidth(st::boxWideWidth);
	if (list.isEmpty()) {
		box->addRow(object_ptr<Ui::FlatLabel>(
			box,
			u"Nothing due today."_q,
			st::boxLabel));
	}
	for (const auto &value : list) {
		const auto item = value.toObject();
		const auto id = int64(item.value(u"id"_q).toDouble());
		const auto leadId = int64(item.value(u"lead_id"_q).toDouble());
		const auto title = item.value(u"title"_q).toString().simplified();
		const auto text = !title.isEmpty()
			? title
			: item.value(u"note"_q).toString().simplified();
		const auto when = item.value(u"date_label"_q).toString();
		box->verticalLayout()->add(object_ptr<Ui::SettingsButton>(
			box,
			rpl::single(when + u": "_q + text)
		))->setClickedCallback([=] {
			const auto done = [=](Fn<void()> close) {
				close();
				CrmRequest(
					&controller->session(),
					u"/api/agent/followups/%1/done"_q.arg(id),
					QByteArray("{}"),
					crl::guard(controller, [=](
							int status,
							QJsonDocument json) {
						controller->showToast((status == 200)
							? u"Done: "_q + text
							: CrmError(status, json));
					}));
			};
			box->closeBox();
			controller->show(Ui::MakeConfirmBox({
				.text = when + u"\n\n"_q
					+ item.value(u"note"_q).toString().left(600),
				.confirmed = done,
				.cancelled = [=](Fn<void()> close) {
					close();
					if (leadId) {
						OpenInCrm(controller, u"/lead/%1"_q.arg(leadId));
					}
				},
				.confirmText = u"Mark done"_q,
				.cancelText = leadId ? u"Open lead"_q : u"Close"_q,
				.strictCancel = true,
			}));
		});
	}
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
}

void LoadDue(
		not_null<Main::Session*> session,
		Fn<void(int, QJsonDocument, QJsonArray)> done) {
	CrmRequest(session, u"/api/agent/followups"_q, {}, [=](
			int status,
			QJsonDocument json) {
		const auto today = json.object().value(u"today"_q).toString();
		auto due = QJsonArray();
		const auto all = json.object().value(u"follow_ups"_q).toArray();
		for (const auto &value : all) {
			if (value.toObject().value(u"due_date"_q).toString() <= today) {
				due.push_back(value);
			}
		}
		done(status, json, due);
	});
}

} // namespace

void FillLeadActions(
		not_null<Ui::PopupMenu*> menu,
		Controller controller,
		not_null<HistoryItem*> item) {
	const auto session = &controller->session();
	LoadChoices(session);
	const auto &choices = ChoicesFor(session);
	const auto id = item->id;
	const auto text = item->originalText().text;
	const auto lead = LeadFor(item);

	if (lead && lead->mine && lead->id) {
		auto calls = Submenu(menu);
		for (const auto &key : choices.results) {
			calls->addAction(StatusLabel(key), [=] {
				WithMyLead(controller, id, [=](ThreadLead lead) {
					LogCall(controller, id, lead, key, false);
				});
			});
		}
		calls->addSeparator();
		auto noted = Submenu(calls.get());
		for (const auto &key : choices.results) {
			noted->addAction(StatusLabel(key), [=] {
				WithMyLead(controller, id, [=](ThreadLead lead) {
					LogCall(controller, id, lead, key, true);
				});
			});
		}
		calls->addAction(u"With a note"_q, std::move(noted));
		menu->addAction(
			u"Log a call"_q,
			std::move(calls),
			&st::menuIconPhone,
			&st::menuIconPhone);

		auto statuses = Submenu(menu);
		for (const auto &status : kStatuses) {
			const auto key = QString::fromLatin1(status.key);
			statuses->addAction(QString::fromLatin1(status.label), [=] {
				WithMyLead(controller, id, [=](ThreadLead lead) {
					ChangeStatus(controller, id, lead, key);
				});
			});
		}
		menu->addAction(
			u"Change status"_q,
			std::move(statuses),
			&st::menuIconTagEdit,
			&st::menuIconTagEdit);
		menu->addAction(u"Lead note..."_q, [=] {
			WithMyLead(controller, id, [=](ThreadLead lead) {
				EditLead(controller, id, lead, QString());
			});
		}, &st::menuIconEdit);
	} else if (lead && !lead->pool && !lead->mine) {
		menu->addAction(u"Received a call for %1"_q.arg(lead->owner), [=] {
			ReceivedCall(controller, id);
		}, &st::menuIconCallsReceive);
	}

	if (const auto offer = OfferedWindow(text)
		; !offer.isEmpty() && !item->out()) {
		menu->addAction(u"Confirm pick-up"_q, [=] {
			PrefillReply(
				controller,
				controller->session().data().history(OfficePeerId()),
				id,
				u"Confirmed ✅ "_q + offer);
		}, &st::menuIconMarkRead);
	}

	static const auto address = QRegularExpression(
		u"[A-Za-z0-9._%+\\-]+@[A-Za-z0-9.\\-]+\\.[A-Za-z]{2,}"_q);
	const auto postEmail = address.match(text).captured(0);
	const auto leadId = (lead && (lead->mine || lead->pool))
		? lead->id
		: int64(0);
	if (!postEmail.isEmpty() || leadId) {
		auto scripts = Submenu(menu);
		for (const auto &tag : choices.email | ranges::views::take(kMaxScripts)) {
			scripts->addAction('#' + tag, [=] {
				if (!postEmail.isEmpty() || !lead || !lead->mine) {
					EmailRequest(controller, id, postEmail, leadId, tag);
					return;
				}
				WithMyLead(controller, id, [=](ThreadLead lead) {
					EmailRequest(controller, id, QString(), lead.id, tag);
				});
			});
		}
		menu->addAction(
			u"Email"_q,
			std::move(scripts),
			&st::menuIconSigned,
			&st::menuIconSigned);
	}
	const auto numbers = FindPhoneNumbers(text);
	const auto postNumber = numbers.empty() ? QString() : numbers.front();
	const auto canText = !postNumber.isEmpty() || (lead && lead->mine);
	if (canText && !choices.text.empty()) {
		auto scripts = Submenu(menu);
		for (const auto &tag : choices.text | ranges::views::take(kMaxScripts)) {
			scripts->addAction('#' + tag, [=] {
				TextRequest(controller, id, postNumber, tag);
			});
		}
		menu->addAction(
			u"Text"_q,
			std::move(scripts),
			&st::menuIconChatBubble,
			&st::menuIconChatBubble);
	}
	menu->addAction(u"#For_MO"_q, [=] {
		if (lead && lead->mine) {
			WithMyLead(controller, id, [=](ThreadLead lead) {
				ForMo(controller, id, lead.id, QString(), QString());
			});
		} else {
			ForMo(controller, id, leadId, postNumber, postEmail);
		}
	}, &st::menuIconShop);
}

void OfferCallLog(
		Controller controller,
		MsgId messageId,
		int64 leadId,
		const QString &business,
		const std::vector<CallResult> &results) {
	const auto lead = ThreadLead{
		.id = leadId,
		.business = business,
		.mine = true,
	};
	const auto prefix = u"internal:calgram_log/"_q;
	const auto other = u"other"_q;
	auto text = TextWithEntities{
		u"Log this call on %1?\n"_q.arg(business),
	};
	for (const auto &result : results) {
		text.append(tr::link(result.label, prefix + result.key));
		text.append(u"   \u00B7   "_q);
	}
	text.append(tr::link(u"Other"_q, prefix + other));

	using WeakToast = base::weak_ptr<Ui::Toast::Instance>;
	static auto Shown = WeakToast();
	if (const auto strong = Shown.get()) {
		strong->hideAnimated();
	}
	const auto toast = std::make_shared<WeakToast>();
	*toast = controller->showToast(Ui::Toast::Config{
		.text = std::move(text),
		.filter = crl::guard(controller, [=](
				const ClickHandlerPtr &handler,
				Qt::MouseButton button) {
			const auto url = handler ? handler->url() : QString();
			const auto strong = toast->get();
			if (button != Qt::LeftButton
				|| !strong
				|| !url.startsWith(prefix)) {
				return false;
			}
			*toast = nullptr; // A double click must not log twice.
			strong->hideAnimated();
			const auto key = url.mid(prefix.size());
			if (key != other) {
				LogCall(controller, messageId, lead, key, false);
				return false;
			}
			controller->show(Box(
				OtherResultBox,
				business,
				crl::guard(controller, [=](QString key) {
					LogCall(controller, messageId, lead, key, true);
				})));
			return false;
		}),
		.duration = kOfferTime,
	});
	Shown = *toast;
}

void AddFollowUpsItem(
		not_null<Ui::VerticalLayout*> menu,
		Controller controller) {
	const auto label = menu->lifetime().make_state<rpl::variable<QString>>(
		u"Follow-ups due"_q);
	const auto button = Settings::AddButtonWithIcon(
		menu,
		label->value(),
		st::mainMenuButton,
		{ &st::menuIconSchedule });
	button->setClickedCallback([=] {
		LoadDue(&controller->session(), crl::guard(controller, [=](
				int status,
				QJsonDocument json,
				QJsonArray due) {
			if (status == 200) {
				controller->show(Box(FollowUpsBox, controller, due));
			} else {
				controller->showToast(CrmError(status, json));
			}
		}));
	});
	LoadDue(&controller->session(), crl::guard(button.get(), [=](
			int status,
			QJsonDocument,
			QJsonArray due) {
		if (status == 200 && !due.isEmpty()) {
			*label = u"Follow-ups due (%1)"_q.arg(due.size());
		}
	}));
}

} // namespace Calgram
