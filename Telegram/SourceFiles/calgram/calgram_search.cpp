/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#include "calgram/calgram_search.h"

#include "base/timer.h"
#include "base/unique_qptr.h"
#include "calgram/calgram_crm.h"
#include "calgram/calgram_panel.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "dialogs/dialogs_key.h"
#include "history/history.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "settings/settings_common.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtGui/QCursor>

namespace Calgram {
namespace {

constexpr auto kTypingPause = crl::time(450);

using Controller = not_null<Window::SessionController*>;

struct Choice {
	const char *key;
	const char *label;
};

constexpr auto kKinds = std::array<Choice, 8>{ {
	{ "all", "All posts" },
	{ "starts", "Thread starts" },
	{ "email", "#email requests" },
	{ "text", "#text requests" },
	{ "good_job", "Good Jobs" },
	{ "pickups", "Pick-up news" },
	{ "calls", "Received / missed calls" },
	{ "dnc", "#DNC_list" },
} };

struct Period {
	int days;
	const char *label;
};

constexpr auto kPeriods = std::array<Period, 6>{ {
	{ 0, "Any time" },
	{ 1, "Today" },
	{ 7, "Last 7 days" },
	{ 30, "Last 30 days" },
	{ 182, "Last 6 months" },
	{ 365, "Last year" },
} };

// What the box searches; kept between openings.
struct Filters {
	QString query;
	int days = 0;
	int64 fromId = 0;
	QString fromName;
	QString kind = u"all"_q;
	bool mine = false;
};

[[nodiscard]] Filters &LastFilters() {
	static auto Last = Filters();
	return Last;
}

struct Agent {
	int64 id = 0;
	QString name;
};

[[nodiscard]] std::vector<Agent> &Roster() {
	static auto List = std::vector<Agent>();
	return List;
}

void LoadRoster(not_null<Main::Session*> session) {
	if (!Roster().empty()) {
		return;
	}
	CrmRequest(session, u"/api/agents/roster"_q, {}, [](
			int status,
			QJsonDocument json) {
		if (status != 200 || !Roster().empty()) {
			return;
		}
		const auto agents = json.object().value(u"agents"_q).toArray();
		for (const auto &value : agents) {
			const auto agent = value.toObject();
			const auto id = int64(agent.value(u"user_id"_q).toDouble());
			const auto name = agent.value(u"name"_q).toString();
			if (id && !name.isEmpty()) {
				Roster().push_back({ id, name });
			}
		}
		ranges::sort(Roster(), [](const Agent &a, const Agent &b) {
			return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
		});
	});
}

[[nodiscard]] QString KindLabel(const QString &key) {
	for (const auto &kind : kKinds) {
		if (key == QLatin1String(kind.key)) {
			return QString::fromLatin1(kind.label);
		}
	}
	return key;
}

[[nodiscard]] QString PeriodLabel(int days) {
	for (const auto &period : kPeriods) {
		if (period.days == days) {
			return QString::fromLatin1(period.label);
		}
	}
	return u"Last %1 days"_q.arg(days);
}

[[nodiscard]] QString FiltersLabel(const Filters &filters) {
	auto parts = QStringList{
		PeriodLabel(filters.days),
		filters.fromId ? filters.fromName : u"Anyone"_q,
		KindLabel(filters.kind),
	};
	if (filters.mine) {
		parts.push_back(u"My leads"_q);
	}
	return u"Filters: "_q + parts.join(u" · "_q);
}

[[nodiscard]] QString FormatPhone(const QString &digits) {
	return (digits.size() == 10)
		? u"(%1) %2-%3"_q.arg(digits.mid(0, 3), digits.mid(3, 3), digits.mid(6))
		: digits;
}

[[nodiscard]] QString LeadText(const QJsonObject &lead) {
	if (lead.isEmpty()) {
		return QString();
	}
	const auto owner = lead.value(u"owner"_q).toString();
	const auto status = lead.value(u"status"_q).toString();
	auto result = (owner == u"Pool"_q)
		? u"Pool lead"_q
		: (owner == u"You"_q)
		? u"Your lead"_q
		: (owner + u"'s lead"_q);
	if (!status.isEmpty()) {
		result += u" (%1)"_q.arg(status);
	}
	return result;
}

void OpenResult(Controller controller, MsgId root, MsgId message, int replies) {
	const auto history = controller->session().data().history(
		OfficePeerId());
	if (replies > 0) {
		// Inside its discussion, as the CRM's links open it.
		controller->showRepliesForMessage(history, root, message);
	} else {
		controller->showPeerHistory(
			OfficePeerId(),
			Window::SectionShow::Way::ClearStack,
			message);
	}
}

void AddText(
		not_null<Ui::VerticalLayout*> to,
		const QString &text,
		bool gray = false) {
	const auto label = to->add(
		object_ptr<Ui::FlatLabel>(to, text, st::boxLabel),
		st::boxRowPadding);
	if (gray) {
		label->setTextColorOverride(st::windowSubTextFg->c);
	}
}

void ShowResults(
		not_null<Ui::GenericBox*> box,
		not_null<Ui::VerticalLayout*> results,
		Controller controller,
		int status,
		const QJsonDocument &json) {
	results->clear();
	if (status != 200) {
		AddText(results, CrmError(status, json));
		results->resizeToWidth(box->width());
		return;
	}
	const auto data = json.object();
	const auto number = data.value(u"number"_q).toObject();
	if (!number.isEmpty()) {
		auto line = FormatPhone(number.value(u"number"_q).toString());
		const auto leads = number.value(u"leads"_q).toArray();
		if (number.value(u"dnc"_q).toBool()) {
			line += u" · Do Not Call"_q;
		}
		if (leads.isEmpty()) {
			line += u" · not in the CRM"_q;
		}
		AddText(results, line);
		for (const auto &value : leads) {
			const auto lead = value.toObject();
			const auto text = LeadText(lead)
				+ u": "_q
				+ lead.value(u"business"_q).toString();
			const auto id = int64(lead.value(u"id"_q).toDouble());
			if (id) {
				const auto button = results->add(
					object_ptr<Ui::SettingsButton>(
						results,
						rpl::single(text + u" - open"_q)));
				button->setClickedCallback([=] {
					box->closeBox();
					OpenInCrm(controller, u"/lead/%1"_q.arg(id));
				});
			} else {
				AddText(results, text, true);
			}
		}
	}
	const auto total = data.value(u"total"_q).toInt();
	const auto list = data.value(u"results"_q).toArray();
	AddText(
		results,
		(total == 0)
			? u"Nothing found."_q
			: (total > list.size())
			? u"%1 discussions, the newest %2:"_q.arg(total).arg(list.size())
			: (total == 1)
			? u"1 discussion:"_q
			: u"%1 discussions:"_q.arg(total),
		true);
	for (const auto &value : list) {
		const auto result = value.toObject();
		const auto root = MsgId(int64(result.value(u"root"_q).toDouble()));
		const auto message = MsgId(
			int64(result.value(u"msg_id"_q).toDouble()));
		const auto replies = result.value(u"replies"_q).toInt();
		const auto title = result.value(u"date"_q).toString()
			+ u" · "_q
			+ result.value(u"title"_q).toString();
		const auto button = results->add(
			object_ptr<Ui::SettingsButton>(results, rpl::single(title)));
		button->setClickedCallback([=] {
			box->closeBox();
			OpenResult(controller, root, message, replies);
		});
		auto details = result.value(u"sender"_q).toString()
			+ u": "_q
			+ result.value(u"snippet"_q).toString();
		auto facts = QStringList();
		if (replies > 0) {
			facts.push_back((replies == 1)
				? u"1 reply"_q
				: u"%1 replies"_q.arg(replies));
		}
		if (result.value(u"good_job"_q).toBool()) {
			facts.push_back(u"Good Job"_q);
		}
		if (const auto lead = LeadText(result.value(u"lead"_q).toObject())
			; !lead.isEmpty()) {
			facts.push_back(lead);
		}
		if (!facts.isEmpty()) {
			details += u"\n"_q + facts.join(u" · "_q);
		}
		AddText(results, details, true);
	}
	results->resizeToWidth(box->width());
}

void SearchBox(
		not_null<Ui::GenericBox*> box,
		Controller controller,
		Filters filters) {
	struct State {
		Filters filters;
		base::Timer timer;
		int request = 0;
		base::unique_qptr<Ui::PopupMenu> menu;
		rpl::variable<QString> label;
	};
	const auto session = &controller->session();
	const auto state = box->lifetime().make_state<State>();
	state->filters = filters;
	state->label = FiltersLabel(filters);
	LoadRoster(session);

	box->setTitle(u"Search the group"_q);
	box->setWidth(st::boxWideWidth * 3 / 2);
	box->setMinHeight(st::boxMaxListHeight);
	box->setMaxHeight(st::boxMaxListHeight);

	const auto top = box->setPinnedToTopContent(
		object_ptr<Ui::VerticalLayout>(box));
	const auto field = top->add(
		object_ptr<Ui::InputField>(
			top,
			st::defaultInputField,
			rpl::single(u"A number in any format, a name, an email or words"_q),
			filters.query),
		st::boxRowPadding);
	const auto filtersButton = top->add(
		object_ptr<Ui::SettingsButton>(top, state->label.value()));
	const auto results = box->addRow(
		object_ptr<Ui::VerticalLayout>(box),
		style::margins());

	const auto run = [=] {
		state->timer.cancel();
		auto &f = state->filters;
		f.query = field->getLastText().trimmed();
		LastFilters() = f;
		state->label = FiltersLabel(f);
		const auto empty = f.query.isEmpty()
			&& f.kind == u"all"_q
			&& !f.days
			&& !f.fromId
			&& !f.mine;
		if (empty) {
			results->clear();
			AddText(
				results,
				u"Type a number in any format, a name, an email or some words."_q,
				true);
			results->resizeToWidth(box->width());
			return;
		}
		auto body = QJsonObject{
			{ u"q"_q, f.query },
			{ u"days"_q, f.days },
			{ u"kind"_q, f.kind },
			{ u"mine"_q, f.mine },
		};
		if (f.fromId) {
			body.insert(u"from_id"_q, double(f.fromId));
		}
		const auto request = ++state->request;
		CrmRequest(
			session,
			u"/api/calgram/search"_q,
			QJsonDocument(body).toJson(QJsonDocument::Compact),
			crl::guard(box.get(), [=](int status, QJsonDocument json) {
				if (request == state->request) {
					ShowResults(box, results, controller, status, json);
				}
			}));
	};
	state->timer.setCallback(run);

	field->changes(
	) | rpl::on_next([=] {
		state->timer.callOnce(kTypingPause);
	}, field->lifetime());
	field->submits(
	) | rpl::on_next([=](Qt::KeyboardModifiers) {
		run();
	}, field->lifetime());

	filtersButton->setClickedCallback([=] {
		state->menu = base::make_unique_q<Ui::PopupMenu>(
			box,
			st::popupMenuWithIcons);
		const auto menu = state->menu.get();
		const auto submenu = [&] {
			return std::make_unique<Ui::PopupMenu>(
				menu,
				st::popupMenuWithIcons);
		};

		auto when = submenu();
		for (const auto &period : kPeriods) {
			const auto days = period.days;
			const auto mark = (state->filters.days == days) ? u"✓ "_q : QString();
			when->addAction(mark + QString::fromLatin1(period.label), [=] {
				state->filters.days = days;
				run();
			});
		}
		menu->addAction(u"When"_q, std::move(when), &st::menuIconSchedule);

		auto from = submenu();
		const auto addFrom = [&](int64 id, const QString &name) {
			const auto mark = (state->filters.fromId == id) ? u"✓ "_q : QString();
			from->addAction(mark + name, [=] {
				state->filters.fromId = id;
				state->filters.fromName = name;
				run();
			});
		};
		addFrom(0, u"Anyone"_q);
		addFrom(int64(session->userId().bare), u"Me"_q);
		for (const auto &agent : Roster()) {
			if (agent.id != int64(session->userId().bare)) {
				addFrom(agent.id, agent.name);
			}
		}
		menu->addAction(u"From"_q, std::move(from), &st::menuIconProfile);

		auto kind = submenu();
		for (const auto &item : kKinds) {
			const auto key = QString::fromLatin1(item.key);
			const auto mark = (state->filters.kind == key) ? u"✓ "_q : QString();
			kind->addAction(mark + QString::fromLatin1(item.label), [=] {
				state->filters.kind = key;
				run();
			});
		}
		menu->addAction(u"Kind of post"_q, std::move(kind), &st::menuIconTagEdit);

		menu->addAction(
			(state->filters.mine ? u"✓ "_q : QString())
				+ u"Only my leads"_q,
			[=] {
				state->filters.mine = !state->filters.mine;
				run();
			},
			&st::menuIconAddToFolder);
		menu->addSeparator();
		menu->addAction(u"Clear filters"_q, [=] {
			const auto query = state->filters.query;
			state->filters = Filters();
			state->filters.query = query;
			run();
		}, &st::menuIconCancel);
		menu->addAction(u"Telegram's own search"_q, [=] {
			box->closeBox();
			controller->searchMessages(
				field->getLastText().trimmed(),
				Dialogs::Key(controller->session().data().history(
					OfficePeerId())));
		}, &st::menuIconSearch);
		menu->popup(QCursor::pos());
	});

	box->setFocusCallback([=] {
		field->setFocusFast();
	});
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	run();
}

// GET /api/calgram/review-queue: { "items": [ { "kind", "msg_id", "agent",
// "date", "snippet" } ], "emails_paused" }, oldest first.
void ReviewQueueBox(
		not_null<Ui::GenericBox*> box,
		Controller controller,
		QJsonObject data) {
	box->setTitle(u"Waiting for review"_q);
	box->setWidth(st::boxWideWidth * 3 / 2);
	box->setMaxHeight(st::boxMaxListHeight);
	const auto container = box->verticalLayout();
	if (data.value(u"emails_paused"_q).toBool()) {
		AddText(container, u"Emails are paused (/resume_emails)."_q);
	}
	const auto items = data.value(u"items"_q).toArray();
	if (items.isEmpty()) {
		AddText(container, u"Nothing is waiting. 👍"_q);
	} else {
		AddText(
			container,
			u"Requests from the last 3 days nobody has answered yet."_q,
			true);
	}
	for (const auto &value : items) {
		const auto item = value.toObject();
		const auto message = MsgId(int64(item.value(u"msg_id"_q).toDouble()));
		const auto title = u"#%1 · %2 · %3"_q.arg(
			item.value(u"kind"_q).toString(),
			item.value(u"agent"_q).toString(),
			item.value(u"date"_q).toString());
		const auto button = container->add(
			object_ptr<Ui::SettingsButton>(container, rpl::single(title)));
		button->setClickedCallback([=] {
			box->closeBox();
			controller->showPeerHistory(
				OfficePeerId(),
				Window::SectionShow::Way::ClearStack,
				message);
		});
		const auto snippet = item.value(u"snippet"_q).toString();
		if (!snippet.isEmpty()) {
			AddText(container, snippet, true);
		}
	}
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
}

void LoadReviewQueue(
		not_null<Main::Session*> session,
		Fn<void(int, QJsonDocument)> done) {
	CrmRequest(session, u"/api/calgram/review-queue"_q, {}, std::move(done));
}

} // namespace

void ShowGroupSearch(Controller controller, const QString &query) {
	auto filters = LastFilters();
	if (!query.isEmpty()) {
		filters = Filters();
		filters.query = query;
	}
	controller->show(Box(SearchBox, controller, filters));
}

bool OpenOwnSearch(
		Controller controller,
		const Dialogs::Key &inChat,
		PeerData *searchFrom) {
	const auto history = inChat.history();
	if (searchFrom
		|| !history
		|| inChat.topic()
		|| inChat.sublist()
		|| !IsOfficePeer(history->peer)) {
		return false;
	}
	ShowGroupSearch(controller);
	return true;
}

void AddSearchMenuItems(
		not_null<Ui::VerticalLayout*> menu,
		Controller controller) {
	Settings::AddButtonWithIcon(
		menu,
		rpl::single(u"Search the group"_q),
		st::mainMenuButton,
		{ &st::menuIconSearch }
	)->setClickedCallback([=] {
		ShowGroupSearch(controller);
	});

	// Reviewers only: the CRM answers 403 to everyone else.
	const auto wrap = menu->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			menu,
			object_ptr<Ui::VerticalLayout>(menu)));
	wrap->toggle(false, anim::type::instant);
	const auto label = wrap->lifetime().make_state<rpl::variable<QString>>(
		u"Waiting for review"_q);
	Settings::AddButtonWithIcon(
		wrap->entity(),
		label->value(),
		st::mainMenuButton,
		{ &st::menuIconSigned }
	)->setClickedCallback([=] {
		LoadReviewQueue(&controller->session(), crl::guard(controller, [=](
				int status,
				QJsonDocument json) {
			if (status == 200) {
				controller->show(
					Box(ReviewQueueBox, controller, json.object()));
			} else {
				controller->showToast(CrmError(status, json));
			}
		}));
	});
	LoadReviewQueue(&controller->session(), crl::guard(wrap, [=](
			int status,
			QJsonDocument json) {
		if (status != 200) {
			return;
		}
		const auto count = json.object().value(u"items"_q).toArray().size();
		if (count > 0) {
			*label = u"Waiting for review (%1)"_q.arg(count);
		}
		wrap->toggle(true, anim::type::instant);
	}));
}

} // namespace Calgram
