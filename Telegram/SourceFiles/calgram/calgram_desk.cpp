/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#include "calgram/calgram_desk.h"

#include "base/flat_set.h"
#include "base/timer.h"
#include "calgram/calgram_actions.h"
#include "calgram/calgram_build.h"
#include "calgram/calgram_crm.h"
#include "calgram/calgram_panel.h"
#include "calgram/calgram_signature.h"
#include "core/application.h"
#include "core/click_handler_types.h"
#include "core/core_settings.h"
#include "core/file_utilities.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_text_entity.h"
#include "main/main_session.h"
#include "platform/platform_notifications_manager.h"
#include "settings/settings_common.h"
#include "ui/boxes/confirm_box.h"
#include "ui/rp_widget.h"
#include "ui/toast/toast.h"
#include "ui/widgets/buttons.h"
#include "ui/wrap/vertical_layout.h"
#include "window/notifications_manager.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QSettings>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>

namespace Calgram {
namespace {

constexpr auto kTick = crl::time(3 * 60 * 1000);
constexpr auto kAskDelay = crl::time(1000);
constexpr auto kPopupTime = crl::time(12 * 1000);
constexpr auto kMaxPopups = 3;
constexpr auto kUpdateCheckEvery = crl::time(4 * 60 * 60 * 1000);
constexpr auto kUpdateToastTime = crl::time(15 * 1000);
constexpr auto kUpdateToastEvery = qint64(20 * 60 * 60);

[[nodiscard]] QSettings &Saved() {
	static QSettings result(u"California Recycles"_q, u"Calgram"_q);
	return result;
}

[[nodiscard]] bool &PopupsEnabled() {
	static auto result = Saved().value(u"crm_popups"_q, true).toBool();
	return result;
}

struct News {
	QString id;
	QString title;
	QString text;
	QString path; // A CRM page, or
	QString url; // a message in the group.
	MsgId post = 0;
};

// Telegram's own notifications need a chat, these are about the CRM.
class Popup final : public Ui::RpWidget {
public:
	Popup(const News &news, Fn<void()> open, Fn<void()> close);

protected:
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;

private:
	const QString _title;
	const QString _text;
	const Fn<void()> _open;
	const Fn<void()> _close;
	base::Timer _hideTimer;

};

Popup::Popup(const News &news, Fn<void()> open, Fn<void()> close)
: _title(news.title)
, _text(news.text.simplified())
, _open(std::move(open))
, _close(std::move(close))
, _hideTimer([=] {
	if (underMouse()) {
		_hideTimer.callOnce(kPopupTime / 4);
	} else {
		_close();
	}
}) {
	setWindowFlags(Qt::WindowFlags(Qt::FramelessWindowHint)
		| Qt::WindowStaysOnTopHint
		| Qt::BypassWindowManagerHint
		| Qt::NoDropShadowWindowHint
		| Qt::Tool);
	setAttribute(Qt::WA_ShowWithoutActivating);
	setAttribute(Qt::WA_OpaquePaintEvent);
	setCursor(Qt::PointingHandCursor);
	resize(st::notifyWidth, st::notifyMinHeight);

	const auto x = Ui::CreateChild<Ui::IconButton>(this, st::notifyClose);
	x->move(
		width() - x->width() - st::notifyClosePos.x(),
		st::notifyClosePos.y());
	x->setClickedCallback(_close);
	x->show();

	_hideTimer.callOnce(kPopupTime);
}

void Popup::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto border = st::notifyBorderWidth;
	p.fillRect(rect(), st::notifyBorder);
	p.fillRect(
		rect().marginsRemoved({ border, border, border, border }),
		st::notificationBg);

	const auto left = st::notifyTextLeft;
	const auto top = st::notifyTextTop;
	const auto titleWidth = width() - 2 * left - st::notifyClose.width;
	p.setFont(st::semiboldFont);
	p.setPen(st::windowBoldFg);
	p.drawText(
		left,
		top + st::semiboldFont->ascent,
		st::semiboldFont->elided(_title, titleWidth));

	const auto textTop = top + st::semiboldFont->height + top / 2;
	p.setFont(st::normalFont);
	p.setPen(st::windowFg);
	p.drawText(
		QRect(
			left,
			textTop,
			width() - 2 * left,
			std::min(
				height() - textTop - border,
				2 * st::normalFont->height)),
		int(Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap),
		_text);
}

void Popup::mousePressEvent(QMouseEvent *e) {
	if (e->button() == Qt::RightButton) {
		_close();
	} else {
		_open();
	}
}

class Desk final : public base::has_weak_ptr {
public:
	explicit Desk(not_null<Main::Session*> session);
	~Desk();

	void event(const QString &kind);
	void update(not_null<Window::SessionController*> controller);
	[[nodiscard]] bool hasUpdate() const {
		return !_updateName.isEmpty();
	}

private:
	void tick();
	void ask();
	void answered(const QJsonArray &items);
	[[nodiscard]] bool telegramShowed(const News &news) const;
	void show(const News &news);
	void open(const News &news);
	void close(not_null<Popup*> popup);
	void placePopups();

	void sent(not_null<HistoryItem*> item);

	void checkForUpdate();
	void offerUpdate();

	const not_null<Main::Session*> _session;
	base::Timer _askTimer;
	base::Timer _tickTimer;
	base::flat_set<QString> _known;
	std::vector<std::unique_ptr<Popup>> _popups;
	crl::time _updateCheckedAt = 0;
	QString _updateName;
	QByteArray _updateSignature;
	int64 _updateSize = 0;
	bool _asking = false;
	bool _started = false;
	bool _downloading = false;
	rpl::lifetime _lifetime;

};

Desk::Desk(not_null<Main::Session*> session)
: _session(session)
, _askTimer([=] { ask(); })
, _tickTimer([=] { tick(); }) {
	_session->data().itemIdChanged(
	) | rpl::on_next([=](const Data::Session::IdChange &change) {
		if (const auto item = _session->data().message(change.newId)) {
			sent(item);
		}
	}, _lifetime);
	_tickTimer.callEach(kTick);
}

Desk::~Desk() = default;

void Desk::event(const QString &kind) {
	if (kind.isEmpty() || kind == u"bell"_q || kind == u"followups"_q) {
		_askTimer.callOnce(kAskDelay);
	}
	if (kind.isEmpty()) {
		checkForUpdate();
	}
}

void Desk::tick() {
	ask(); // A follow-up at 2:30 has no event at 2:30.
	checkForUpdate();
	offerUpdate();
}

void Desk::ask() {
	if (_asking) {
		return;
	}
	_asking = true;
	CrmRequest(
		_session,
		u"/api/calgram/popups"_q,
		QByteArray(),
		crl::guard(this, [=](int status, QJsonDocument json) {
			_asking = false;
			if (status == 200) {
				answered(json.object().value(u"items"_q).toArray());
			}
		}));
}

void Desk::answered(const QJsonArray &items) {
	// What was there before Calgram started, or came while the agent was
	// looking at it, is in the CRM panel's bell.
	const auto silent = !_started
		|| !PopupsEnabled()
		|| Core::App().hasActiveWindow(_session);
	_started = true;
	if (!silent
		&& (Core::App().passcodeLocked()
			|| Platform::Notifications::SkipToastForCustom())) {
		return; // Presenting or locked: shown afterwards.
	}
	auto fresh = std::vector<News>();
	for (const auto &value : items) {
		const auto item = value.toObject();
		const auto id = item.value(u"id"_q).toString();
		if (id.isEmpty() || !_known.emplace(id).second || silent) {
			continue;
		}
		auto news = News{
			.id = id,
			.title = item.value(u"title"_q).toString(),
			.text = item.value(u"text"_q).toString(),
			.path = item.value(u"path"_q).toString(),
			.url = item.value(u"url"_q).toString(),
			.post = MsgId(qint64(item.value(u"post"_q).toDouble())),
		};
		if (!telegramShowed(news)) {
			fresh.push_back(std::move(news));
		}
	}
	const auto count = int(fresh.size());
	if (count > kMaxPopups) {
		fresh.resize(kMaxPopups - 1);
		fresh.push_back({
			.title = u"%1 more in the CRM"_q.arg(count - kMaxPopups + 1),
			.text = u"They're under the bell."_q,
			.path = u"/home"_q,
		});
	}
	for (const auto &news : fresh) {
		show(news);
	}
}

// A mention is Telegram's own notification already, when those are on.
bool Desk::telegramShowed(const News &news) const {
	if (!news.post || !Core::App().settings().desktopNotify()) {
		return false;
	}
	const auto item = _session->data().message(OfficePeerId(), news.post);
	return item && item->mentionsMe();
}

void Desk::show(const News &news) {
	while (int(_popups.size()) >= kMaxPopups) {
		close(_popups.front().get());
	}
	const auto raw = std::make_shared<Popup*>(nullptr);
	auto popup = std::make_unique<Popup>(news, crl::guard(this, [=] {
		close(*raw);
		open(news);
	}), crl::guard(this, [=] {
		close(*raw);
	}));
	*raw = popup.get();
	_popups.push_back(std::move(popup));
	placePopups();
	(*raw)->show();
}

void Desk::placePopups() {
	// Above the corner where Windows and Telegram show theirs.
	const auto screen = Window::Notifications::NotificationDisplayRect(
		Core::App().activePrimaryWindow());
	const auto step = st::notifyMinHeight + st::notifyDeltaY;
	auto bottom = screen.y() + screen.height() - 2 * step;
	for (const auto &popup : _popups) {
		popup->move(
			screen.x() + screen.width() - popup->width() - st::notifyDeltaX,
			bottom - popup->height());
		bottom -= step;
	}
}

void Desk::close(not_null<Popup*> popup) {
	const auto i = ranges::find(
		_popups,
		popup.get(),
		&std::unique_ptr<Popup>::get);
	if (i == end(_popups)) {
		return;
	}
	// Called from its own click: not deleted right here.
	const auto raw = i->release();
	_popups.erase(i);
	raw->hide();
	raw->deleteLater();
	placePopups();
}

void Desk::open(const News &news) {
	const auto window = _session->tryResolveWindow();
	if (!window) {
		return;
	}
	window->window().activate();
	if (!news.url.isEmpty()) {
		HiddenUrlClickHandler::Open(
			news.url,
			QVariant::fromValue(ClickHandlerContext{
				.sessionWindow = base::make_weak(window),
			}));
	} else if (!news.path.isEmpty()) {
		OpenInCrm(window, news.path);
	}
	if (!news.id.isEmpty()) {
		const auto body = QJsonObject{
			{ u"ids"_q, QJsonArray{ news.id } },
		};
		CrmRequest(
			_session,
			u"/api/notifications/seen"_q,
			QJsonDocument(body).toJson(QJsonDocument::Compact),
			[](int, QJsonDocument) {});
	}
}

// The agent's post has reached the group: if it's about a call on their
// own lead, the CRM says which results to offer.
void Desk::sent(not_null<HistoryItem*> item) {
	const auto text = item->originalText().text;
	if (!item->out()
		|| !item->isRegular()
		|| !IsOfficeChat(item)
		|| text.isEmpty()) {
		return;
	}
	const auto id = item->id;
	auto body = QJsonObject{ { u"text"_q, text } };
	if (const auto reply = item->replyToId()) {
		body.insert(u"reply_to"_q, QJsonValue(qint64(reply.bare)));
	}
	CrmRequest(
		_session,
		u"/api/calgram/call-offer"_q,
		QJsonDocument(body).toJson(QJsonDocument::Compact),
		crl::guard(this, [=](int status, QJsonDocument json) {
			const auto lead = json.object().value(u"lead"_q).toObject();
			const auto window = _session->tryResolveWindow();
			if (status != 200 || lead.isEmpty() || !window) {
				return;
			}
			auto results = std::vector<CallResult>();
			const auto list = json.object().value(u"results"_q).toArray();
			for (const auto &value : list) {
				const auto result = value.toObject();
				results.push_back({
					.key = result.value(u"key"_q).toString(),
					.label = result.value(u"label"_q).toString(),
				});
			}
			OfferCallLog(
				window,
				id,
				int64(lead.value(u"id"_q).toDouble()),
				lead.value(u"business_name"_q).toString(),
				results);
		}));
}

void Desk::checkForUpdate() {
	if (!kBuildNumber
		|| (_updateCheckedAt
			&& crl::now() - _updateCheckedAt < kUpdateCheckEvery)) {
		return;
	}
	_updateCheckedAt = crl::now();
	CrmRequest(
		_session,
		u"/api/calgram/download/info"_q,
		QByteArray(),
		crl::guard(this, [=](int status, QJsonDocument json) {
			const auto info = json.object();
			const auto name = QFileInfo(
				info.value(u"name"_q).toString()).fileName();
			// From the name, because that is what's signed.
			const auto build = name.section(QChar('-'), 1, 1).toInt();
			const auto signature = QByteArray::fromBase64(
				info.value(u"signature"_q).toString().toLatin1());
			if (status == 200 && build > kBuildNumber) {
				if (signature.isEmpty()) {
					LOG(("Calgram: the new build isn't signed, not offered."));
					return;
				}
				_updateSignature = signature;
				_updateName = name;
				_updateSize = int64(info.value(u"size"_q).toDouble());
				offerUpdate();
			}
		}));
}

// Once a day, while the agent is looking. The main menu always has it.
void Desk::offerUpdate() {
	const auto window = _session->tryResolveWindow();
	if (!hasUpdate()
		|| _downloading
		|| !window
		|| !Core::App().hasActiveWindow(_session)) {
		return;
	}
	const auto now = QDateTime::currentSecsSinceEpoch();
	const auto last = Saved().value(u"update_offered"_q).toLongLong();
	if (now - last < kUpdateToastEvery) {
		return;
	}
	Saved().setValue(u"update_offered"_q, now);
	const auto weak = base::make_weak(this);
	const auto toast = std::make_shared<base::weak_ptr<Ui::Toast::Instance>>();
	auto text = TextWithEntities{ u"A new Calgram is ready.  "_q };
	text.append(tr::link(u"Download it"_q, u"internal:calgram_update"_q));
	*toast = window->showToast(Ui::Toast::Config{
		.text = std::move(text),
		.filter = crl::guard(window, [=](
				const ClickHandlerPtr &,
				Qt::MouseButton button) {
			if (button == Qt::LeftButton) {
				if (const auto strong = toast->get()) {
					strong->hideAnimated();
				}
				if (const auto strong = weak.get()) {
					strong->update(window);
				}
			}
			return false;
		}),
		.duration = kUpdateToastTime,
	});
}

void Desk::update(not_null<Window::SessionController*> controller) {
	if (_downloading || !hasUpdate()) {
		return;
	}
	_downloading = true;
	controller->showToast(u"Downloading the new Calgram..."_q);
	const auto folder = File::DefaultDownloadPath(_session);
	QDir().mkpath(folder);
	const auto path = QDir(folder).absoluteFilePath(_updateName);
	const auto weak = base::make_weak(controller);
	const auto name = _updateName;
	const auto signature = _updateSignature;
	CrmDownload(
		_session,
		u"/api/calgram/download"_q,
		path,
		_updateSize,
		crl::guard(this, [=](bool saved) {
			_downloading = false;
			const auto good = saved
				&& UpdateSignatureGood(path, name, signature);
			if (saved && !good) {
				LOG(("Calgram: %1 has a wrong signature, removed.").arg(name));
				QFile::remove(path);
			}
			const auto strong = weak.get();
			if (!strong) {
				return;
			} else if (!saved) {
				strong->showToast(
					u"Couldn't download it. Try again from the menu."_q);
				return;
			} else if (!good) {
				strong->showToast(
					u"This download isn't a real Calgram update, so it was removed. Tell Erwin."_q);
				return;
			}
			strong->show(Ui::MakeConfirmBox({
				.text = u"%1 is in your Downloads. Quit Calgram, open the zip and put the new Calgram.exe where your old one is. Your chats stay."_q.arg(_updateName),
				.confirmed = [=](Fn<void()> close) {
					close();
					File::ShowInFolder(path);
				},
				.confirmText = u"Show it"_q,
				.cancelText = u"Later"_q,
			}));
		}));
}

[[nodiscard]] base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<Desk>> &Desks() {
	static auto result = base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<Desk>>();
	return result;
}

} // namespace

void DeskEvent(not_null<Main::Session*> session, const QString &kind) {
	auto i = Desks().find(session);
	if (i == end(Desks())) {
		i = Desks().emplace(session, std::make_unique<Desk>(session)).first;
		session->lifetime().add([=] { Desks().remove(session); });
	}
	i->second->event(kind);
}

void AddDeskMenuItems(
		not_null<Ui::VerticalLayout*> menu,
		not_null<Window::SessionController*> controller) {
	const auto session = &controller->session();
	const auto i = Desks().find(session);
	if (i == end(Desks())) {
		return;
	}
	if (i->second->hasUpdate()) {
		Settings::AddButtonWithIcon(
			menu,
			rpl::single(u"Update Calgram"_q),
			st::mainMenuButton,
			{ &st::menuIconDownload }
		)->setClickedCallback([=] {
			const auto j = Desks().find(session);
			if (j != end(Desks())) {
				j->second->update(controller);
			}
		});
	}
	const auto popups = Settings::AddButtonWithIcon(
		menu,
		rpl::single(u"CRM popups"_q),
		st::mainMenuButton,
		{ &st::menuIconNotifications });
	popups->toggleOn(rpl::single(PopupsEnabled()));
	popups->toggledChanges(
	) | rpl::on_next([=](bool enabled) {
		PopupsEnabled() = enabled;
		Saved().setValue(u"crm_popups"_q, enabled);
	}, popups->lifetime());
}

} // namespace Calgram
