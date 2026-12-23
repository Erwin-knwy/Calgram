/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#include "calgram/calgram_theme.h"

#include "base/random.h"
#include "base/timer.h"
#include "calgram/calgram_crm.h"
#include "calgram/calgram_desk.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "main/main_session.h"
#include "settings.h"
#include "settings/settings_common.h"
#include "ui/boxes/single_choice_box.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/buttons.h"
#include "ui/wrap/vertical_layout.h"
#include "window/themes/window_theme.h"
#include "window/window_session_controller.h"
#include "styles/style_menu_icons.h"
#include "styles/style_window.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>

namespace Calgram {
namespace {

constexpr auto kAskDelay = crl::time(300);
constexpr auto kFirstRetry = crl::time(5 * 1000);
constexpr auto kLongestRetry = crl::time(5 * 60 * 1000);
constexpr auto kNotAnAgentRetry = crl::time(60 * 60 * 1000);
constexpr auto kGoodConnection = crl::time(60 * 1000);

struct Look {
	QString key;
	QString label;
};

[[nodiscard]] QString ThemesFolder() {
	return QFileInfo(cWorkingDir() + u"tdata/calgram"_q).absoluteFilePath();
}

// The version of the CRM's theme on screen, empty if it is another theme.
[[nodiscard]] QString ShownVersion() {
	const auto path = Window::Theme::Background()->themeObject().pathAbsolute;
	if (path.isEmpty()) {
		return QString();
	}
	const auto info = QFileInfo(path);
	return (info.absolutePath() == ThemesFolder())
		? info.completeBaseName()
		: QString();
}

[[nodiscard]] bool GoodVersion(const QString &version) {
	return !version.isEmpty()
		&& ranges::all_of(version, [](QChar ch) {
			return ch.isLetterOrNumber();
		});
}

void WearTheme(
		const QString &version,
		bool night,
		const QByteArray &content) {
	if (Window::Theme::Background()->editingTheme()) {
		return; // Somebody is making a theme in Telegram's editor.
	}
	const auto folder = QDir(ThemesFolder());
	const auto name = version + u".tdesktop-theme"_q;
	const auto path = folder.filePath(name);
	QDir().mkpath(folder.absolutePath());
	auto file = QFile(path);
	if (!file.open(QIODevice::WriteOnly)
		|| file.write(content) != content.size()) {
		LOG(("Calgram: couldn't write the theme to %1.").arg(path));
		return;
	}
	file.close();

	auto &settings = Core::App().settings();
	if (settings.systemDarkModeEnabled()) {
		// Windows' own light or dark would switch the CRM's away.
		settings.setSystemDarkModeEnabled(false);
		Core::App().saveSettingsDelayed();
	}

	// Kept right after it's applied, so nothing asks "Keep this theme?".
	if (Window::Theme::IsNightMode() != night) {
		Window::Theme::ToggleNightMode(path);
	} else {
		Window::Theme::Apply(path);
	}
	Window::Theme::KeepApplied();

	if (ShownVersion() != version) {
		LOG(("Calgram: Telegram didn't take the theme %1.").arg(path));
		return;
	}
	for (const auto &old : folder.entryList(QDir::Files)) {
		if (old != name) {
			QFile::remove(folder.filePath(old));
		}
	}
}

// Asks the CRM for the look, wears it, and listens for changes. Every new
// connection starts with asking, so nothing said in between is missed.
class Follower final : public base::has_weak_ptr {
public:
	explicit Follower(not_null<Main::Session*> session)
	: _session(session)
	, _askTimer([=] { ask(); }) {
		_askTimer.callOnce(kAskDelay);
	}

	[[nodiscard]] const std::vector<Look> &looks() const {
		return _looks;
	}
	[[nodiscard]] QString look() const {
		return _look;
	}
	[[nodiscard]] bool dark() const {
		return _dark;
	}

	void setLook(const QString &key, Fn<void(QString)> failed) {
		save(u"ui_mode"_q, key, std::move(failed));
	}
	void setDark(bool dark, Fn<void(QString)> failed) {
		_dark = dark;
		const auto value = dark ? u"dark"_q : u"light"_q;
		save(u"theme_mode"_q, value, [=](QString error) {
			_dark = !dark;
			failed(error);
		});
	}

private:
	void save(
			const QString &field,
			const QString &value,
			Fn<void(QString)> failed) {
		const auto body = QJsonObject{ { field, value } };
		CrmRequest(
			_session,
			u"/api/me/ui-theme"_q,
			QJsonDocument(body).toJson(QJsonDocument::Compact),
			crl::guard(this, [=](int status, QJsonDocument json) {
				if (status == 200) {
					ask();
				} else {
					failed(CrmError(status, json));
				}
			}));
	}

	void ask() {
		if (_asking) {
			_askAgain = true;
			return;
		}
		_asking = true;
		_askTimer.cancel();
		CrmRequest(
			_session,
			u"/api/calgram/theme?have="_q + ShownVersion(),
			QByteArray(),
			crl::guard(this, [=](int status, QJsonDocument json) {
				_asking = false;
				if (status == 200) {
					answered(json.object());
				}
				if (_askAgain) {
					_askAgain = false;
					ask();
				} else if (status == 200) {
					listen();
				} else if (status == 401 || status == 403 || status == 404) {
					// Not one of our agents.
					_askTimer.callOnce(kNotAnAgentRetry);
				} else {
					retry();
				}
			}));
	}

	void answered(const QJsonObject &data) {
		_look = data.value(u"look"_q).toString();
		_dark = (data.value(u"mode"_q).toString() == u"dark"_q);
		_looks.clear();
		for (const auto &value : data.value(u"looks"_q).toArray()) {
			const auto look = value.toObject();
			_looks.push_back({
				.key = look.value(u"key"_q).toString(),
				.label = look.value(u"label"_q).toString(),
			});
		}
		// Only sent when it isn't the one on screen.
		const auto content = QByteArray::fromBase64(
			data.value(u"theme"_q).toString().toLatin1());
		const auto version = data.value(u"version"_q).toString();
		if (!content.isEmpty() && GoodVersion(version)) {
			WearTheme(version, data.value(u"night"_q).toBool(), content);
		}
	}

	void listen() {
		if (_listening) {
			return;
		}
		_listening = true;
		_listeningSince = crl::now();
		DeskEvent(_session, QString());
		CrmListen(_session, crl::guard(this, [=](QJsonObject event) {
			const auto kind = event.value(u"kind"_q).toString();
			if (!kind.isEmpty()) {
				DeskEvent(_session, kind);
			}
			if (kind == u"me"_q) {
				_askTimer.callOnce(kAskDelay);
			} else if (kind == u"build"_q) {
				// A new CRM version may have other colors. Not all at once.
				_askTimer.callOnce(
					kFirstRetry + base::RandomIndex(60 * 1000));
			}
		}), crl::guard(this, [=] {
			_listening = false;
			if (crl::now() - _listeningSince > kGoodConnection) {
				_retryDelay = kFirstRetry;
			}
			retry();
		}));
	}

	void retry() {
		_askTimer.callOnce(_retryDelay + base::RandomIndex(5 * 1000));
		_retryDelay = std::min(_retryDelay * 2, kLongestRetry);
	}

	const not_null<Main::Session*> _session;
	base::Timer _askTimer;
	std::vector<Look> _looks;
	QString _look;
	crl::time _retryDelay = kFirstRetry;
	crl::time _listeningSince = 0;
	bool _dark = false;
	bool _asking = false;
	bool _askAgain = false;
	bool _listening = false;

};

[[nodiscard]] base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<Follower>> &Followers() {
	static auto result = base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<Follower>>();
	return result;
}

// Null until the CRM has given this account a theme.
[[nodiscard]] Follower *FollowerFor(not_null<Main::Session*> session) {
	const auto i = Followers().find(session);
	return (i != end(Followers()) && !i->second->looks().empty())
		? i->second.get()
		: nullptr;
}

void LooksBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller,
		std::vector<Look> looks,
		QString current) {
	auto options = std::vector<QString>();
	auto selected = -1;
	for (const auto &look : looks) {
		if (look.key == current) {
			selected = int(options.size());
		}
		options.push_back(look.label);
	}
	const auto choose = [=](int index) {
		if (const auto follower = FollowerFor(&controller->session())) {
			follower->setLook(looks[index].key, crl::guard(controller, [=](
					QString error) {
				controller->showToast(error);
			}));
		}
	};
	SingleChoiceBox(box, {
		.title = rpl::single(u"Look, here and in the CRM"_q),
		.options = options,
		.initialSelection = selected,
		.callback = choose,
	});
}

} // namespace

void FollowCrmTheme(not_null<Main::Session*> session) {
	if (Followers().contains(session)) {
		return;
	}
	Followers().emplace(session, std::make_unique<Follower>(session));
	session->lifetime().add([=] { Followers().remove(session); });
}

bool HasCrmTheme(Window::SessionController *controller) {
	return controller && FollowerFor(&controller->session());
}

void AddLookMenuItem(
		not_null<Ui::VerticalLayout*> menu,
		not_null<Window::SessionController*> controller) {
	if (!HasCrmTheme(controller)) {
		return;
	}
	Settings::AddButtonWithIcon(
		menu,
		rpl::single(u"Look"_q),
		st::mainMenuButton,
		{ &st::menuIconPalette }
	)->setClickedCallback([=] {
		if (const auto follower = FollowerFor(&controller->session())) {
			controller->show(Box(
				LooksBox,
				controller,
				follower->looks(),
				follower->look()));
		}
	});
}

std::optional<bool> CrmDark(not_null<Window::SessionController*> controller) {
	const auto follower = FollowerFor(&controller->session());
	return follower ? std::make_optional(follower->dark()) : std::nullopt;
}

bool SetCrmDark(
		not_null<Window::SessionController*> controller,
		bool dark,
		Fn<void()> failed) {
	const auto follower = FollowerFor(&controller->session());
	if (!follower) {
		return false;
	}
	if (follower->dark() != dark) {
		follower->setDark(dark, crl::guard(controller, [=](QString error) {
			controller->showToast(error);
			failed();
		}));
	}
	return true;
}

} // namespace Calgram
