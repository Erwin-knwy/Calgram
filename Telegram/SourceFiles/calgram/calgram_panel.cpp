/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#include "calgram/calgram_panel.h"

#include "calgram/calgram_compose.h"
#include "calgram/calgram_crm.h"
#include "core/application.h"
#include "core/click_handler_types.h"
#include "core/core_settings.h"
#include "core/file_utilities.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "storage/storage_account.h"
#include "ui/chat/attach/attach_bot_webview.h"
#include "ui/toast/toast.h"
#include "ui/widgets/labels.h"
#include "webview/webview_embed.h"
#include "webview/webview_interface.h"
#include "window/section_memento.h"
#include "window/section_widget.h"
#include "window/window_session_controller.h"
#include "styles/style_chat.h"
#include "styles/style_layers.h"

#include <QtCore/QDir>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QSettings>
#include <QtCore/QUrl>

namespace Calgram {
namespace {

constexpr auto kDefaultWidth = 560;
constexpr auto kSignInAgainAfter = crl::time(60 * 1000);

[[nodiscard]] QSettings &Settings() {
	static QSettings result(u"California Recycles"_q, u"Calgram"_q);
	return result;
}

[[nodiscard]] bool &EnabledValue() {
	static auto result = Settings().value(u"crm_panel"_q, true).toBool();
	return result;
}

[[nodiscard]] QByteArray JsString(const QString &text) {
	const auto array = QJsonDocument(QJsonArray{ text }).toJson(
		QJsonDocument::Compact);
	return array.mid(1, array.size() - 2);
}

[[nodiscard]] bool IsCrmUrl(const QUrl &url) {
	const auto crm = QUrl(QString::fromLatin1(kCrmUrl));
	return (url.scheme() == crm.scheme())
		&& (url.host() == crm.host())
		&& (url.port(-1) == -1)
		&& url.path().startsWith(crm.path() + '/');
}

class Panel;

[[nodiscard]] base::flat_map<
		not_null<Window::SessionController*>,
		not_null<Panel*>> &Panels() {
	static auto result = base::flat_map<
		not_null<Window::SessionController*>,
		not_null<Panel*>>();
	return result;
}

// The thread each window shows, kept for a panel opened later.
[[nodiscard]] base::flat_map<
		not_null<Window::SessionController*>,
		MsgId> &Threads() {
	static auto result = base::flat_map<
		not_null<Window::SessionController*>,
		MsgId>();
	return result;
}

class Panel final : public Window::SectionWidget {
public:
	Panel(
		QWidget *parent,
		not_null<Window::SessionController*> controller);
	~Panel();

	void openPage(const QString &path);
	void threadChanged();

	bool showInternal(
			not_null<Window::SectionMemento*> memento,
			const Window::SectionShow &params) override {
		return false;
	}
	bool floatPlayerHandleWheelEvent(QEvent *e) override {
		return false;
	}
	QRect floatPlayerAvailableRect() override {
		return mapToGlobal(rect());
	}

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;
	void showFinishedHook() override;

private:
	void create();
	void signIn();
	void showText(const QString &text);
	void updateWebviewGeometry();
	void updateWebviewVisibility();
	[[nodiscard]] bool navigation(const QString &uri, bool newWindow);
	void message(const Webview::Message &message);
	void saveFile(const QString &name, const QByteArray &content);

	std::unique_ptr<Webview::Window> _webview;
	object_ptr<Ui::FlatLabel> _text;
	QString _page;
	crl::time _signInAt = 0;
	bool _ready = false;

};

Panel::Panel(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: SectionWidget(parent, controller)
, _text(this, st::boxLabel) {
	Panels().remove(controller);
	Panels().emplace(controller, this);

	// The browser is a native window: it would cover boxes and menus.
	rpl::merge(
		controller->gifPauseLevelChanged(),
		controller->widget()->ui_boxShownValue() | rpl::to_empty
	) | rpl::on_next([=] {
		updateWebviewVisibility();
	}, lifetime());

	create();
}

Panel::~Panel() {
	const auto i = Panels().find(controller());
	if (i != end(Panels()) && i->second.get() == this) {
		Panels().erase(i);
	}
	_webview = nullptr;
}

void Panel::create() {
	const auto available = Webview::Availability();
	if (available.error != Webview::Available::Error::None) {
		showText(u"The CRM needs Microsoft Edge WebView2 here.\n"_q
			+ Ui::BotWebView::ErrorText(available).text);
		return;
	}
	showText(u"Opening the CRM..."_q);
	_webview = std::make_unique<Webview::Window>(
		this,
		Webview::WindowConfig{
			.opaqueBg = st::windowBg->c,
			.storageId = session().local().resolveStorageIdOther(),
		});
	if (!_webview->widget()) {
		_webview = nullptr;
		showText(u"Couldn't start the CRM's browser."_q);
		return;
	}
	_webview->setNavigationPolicyHandler([=](
			const QString &uri,
			bool newWindow) {
		return navigation(uri, newWindow);
	});
	_webview->setNavigationStartHandler([=] {
		_ready = false;
	});
	_webview->setMessageHandler([=](Webview::Message value) {
		message(value);
	});
	updateWebviewGeometry();
	updateWebviewVisibility();
	signIn();
}

void Panel::signIn() {
	_ready = false;
	_signInAt = crl::now();
	CrmInitData(&session(), crl::guard(this, [=](QString initData) {
		if (initData.isEmpty()) {
			_webview = nullptr;
			showText(u"Couldn't sign in to the CRM. To try again, turn CRM panel off and on in the main menu."_q);
		} else if (_webview && _webview->widget()) {
			_webview->navigate(QString::fromLatin1(kCrmUrl)
				+ u"/calgram#"_q
				+ QString::fromLatin1(QUrl::toPercentEncoding(initData)));
		}
	}));
}

void Panel::openPage(const QString &path) {
	if (!_ready || !_webview || !_webview->widget()) {
		_page = path;
		return;
	}
	_webview->eval("window.calgramOpen(" + JsString(path) + ");");
}

void Panel::threadChanged() {
	if (!_ready || !_webview || !_webview->widget()) {
		return;
	}
	const auto i = Threads().find(controller());
	const auto id = (i != end(Threads())) ? i->second : MsgId();
	_webview->eval("window.calgramThread("
		+ QByteArray::number(qint64(id.bare))
		+ ");");
}

bool Panel::navigation(const QString &uri, bool newWindow) {
	const auto url = QUrl(uri);
	const auto scheme = url.scheme().toLower();
	const auto telegram = (scheme == u"tg"_q)
		&& (url.host() == u"privatepost"_q || url.host() == u"resolve"_q);
	if (telegram) {
		const auto window = base::make_weak(controller());
		crl::on_main(this, [=] {
			Core::App().openLocalUrl(
				uri,
				QVariant::fromValue(ClickHandlerContext{
					.sessionWindow = window,
				}));
		});
		return false;
	} else if (newWindow) {
		return (scheme == u"https"_q) || (scheme == u"http"_q);
	} else if (!IsCrmUrl(url)) {
		if (scheme == u"https"_q || scheme == u"http"_q) {
			File::OpenUrl(uri);
		}
		return false;
	} else if (url.path().endsWith(u"/crm/login"_q)) {
		// The session ended: sign in again, but not in a loop.
		crl::on_main(this, [=] {
			if (crl::now() - _signInAt > kSignInAgainAfter) {
				signIn();
			} else {
				_webview = nullptr;
				showText(u"The CRM signed you out."_q);
			}
		});
		return false;
	}
	return true;
}

void Panel::message(const Webview::Message &message) {
	if (!IsCrmUrl(QUrl(QString::fromStdString(message.sourceUrl)))) {
		return;
	}
	const auto json = QJsonDocument::fromJson(
		QByteArray::fromStdString(message.text)
	).object().value(u"calgram"_q).toObject();
	const auto type = json.value(u"type"_q).toString();
	if (type == u"ready"_q) {
		_ready = true;
		threadChanged();
		if (const auto page = base::take(_page); !page.isEmpty()) {
			openPage(page);
		}
	} else if (type == u"post"_q) {
		const auto text = json.value(u"text"_q).toString();
		const auto reply = MsgId(qint64(json.value(u"reply"_q).toDouble()));
		const auto peer = session().data().peerLoaded(OfficePeerId());
		if (peer && !text.isEmpty()) {
			crl::on_main(this, [=] {
				PrefillReply(
					controller(),
					peer->owner().history(peer),
					reply,
					text);
			});
		}
	} else if (type == u"save"_q) {
		const auto name = json.value(u"name"_q).toString();
		const auto content = QByteArray::fromBase64(
			json.value(u"data"_q).toString().toLatin1());
		crl::on_main(this, [=] {
			saveFile(name, content);
		});
	}
}

void Panel::saveFile(const QString &name, const QByteArray &content) {
	static const auto unsafe = QRegularExpression(
		u"[\\\\/:*?\"<>|\\x00-\\x1f]"_q);
	auto clean = name;
	clean.replace(unsafe, u"_"_q);
	const auto folder = File::DefaultDownloadPath(&session());
	QDir().mkpath(folder);
	FileDialog::GetWritePath(
		this,
		u"Save file"_q,
		u"All files (*.*)"_q,
		folder + (clean.isEmpty() ? u"crm-file"_q : clean),
		crl::guard(this, [=](QString &&path) {
			if (path.isEmpty()) {
				return;
			}
			auto file = QFile(path);
			const auto saved = file.open(QIODevice::WriteOnly)
				&& (file.write(content) == content.size());
			controller()->showToast(saved
				? (u"Saved "_q + QFileInfo(path).fileName())
				: u"Couldn't save the file there."_q);
		}));
}

void Panel::showText(const QString &text) {
	_text->setText(text);
	_text->show();
	updateWebviewGeometry();
}

void Panel::updateWebviewGeometry() {
	// The first pixels are the column's resize handle.
	const auto left = st::historyResizeWidth;
	const auto skip = st::boxRowPadding.left();
	_text->resizeToWidth(std::max(width() - 2 * skip, 1));
	_text->moveToLeft(skip, skip);
	if (const auto view = _webview ? _webview->widget() : nullptr) {
		view->setGeometry(left, 0, std::max(width() - left, 1), height());
	}
}

void Panel::updateWebviewVisibility() {
	if (const auto view = _webview ? _webview->widget() : nullptr) {
		view->setVisible(!controller()->isLayerShown());
	}
}

void Panel::showFinishedHook() {
	updateWebviewVisibility();
}

void Panel::resizeEvent(QResizeEvent *e) {
	updateWebviewGeometry();
}

void Panel::paintEvent(QPaintEvent *e) {
	QPainter(this).fillRect(e->rect(), st::windowBg);
}

class PanelMemento final : public Window::SectionMemento {
public:
	object_ptr<Window::SectionWidget> createWidget(
			QWidget *parent,
			not_null<Window::SessionController*> controller,
			Window::Column column,
			const QRect &geometry) override {
		auto result = object_ptr<Panel>(parent, controller);
		result->setGeometry(geometry);
		return std::move(result);
	}
	bool instant() const override {
		return true;
	}

};

} // namespace

bool CrmPanelEnabled() {
	return EnabledValue();
}

void SetCrmPanelEnabled(
		not_null<Window::SessionController*> controller,
		bool enabled) {
	EnabledValue() = enabled;
	Settings().setValue(u"crm_panel"_q, enabled);

	// Close the column and, for the CRM, open it again with the panel.
	const auto weak = base::make_weak(controller);
	controller->closeThirdSection();
	if (!enabled) {
		return;
	}
	crl::on_main(controller, [=] {
		const auto strong = weak.get();
		if (!strong || !strong->canShowThirdSection()) {
			return;
		}
		Core::App().settings().setThirdSectionInfoEnabled(true);
		Core::App().saveSettingsDelayed();
		strong->resizeForThirdSection();
		strong->updateColumnLayout();
	});
}

bool CrmPanelWanted(not_null<Window::SessionController*> controller) {
	return EnabledValue()
		&& controller->session().data().peerLoaded(OfficePeerId());
}

std::shared_ptr<Window::SectionMemento> CrmPanelMemento(
		not_null<Window::SessionController*> controller) {
	// Once per default: a wider one also reaches those who had the old one,
	// and a column dragged wider than it stays as it is.
	if (Settings().value(u"crm_panel_width"_q).toInt() < kDefaultWidth) {
		Settings().setValue(u"crm_panel_width"_q, kDefaultWidth);
		const auto width = style::ConvertScale(kDefaultWidth);
		crl::on_main(controller, [=] {
			auto &settings = Core::App().settings();
			settings.setThirdColumnWidth(
				std::max(settings.thirdColumnWidth(), width));
			Core::App().saveSettingsDelayed();
		});
	}
	return std::make_shared<PanelMemento>();
}

bool IsCrmPanel(QWidget *section) {
	return dynamic_cast<Panel*>(section) != nullptr;
}

void OpenInCrm(
		not_null<Window::SessionController*> controller,
		const QString &path) {
	const auto i = Panels().find(controller);
	if (i != end(Panels()) && i->second->isVisible()) {
		i->second->openPage(path);
	} else {
		OpenCrmPage(u"/app"_q + path);
	}
}

void KeepOffCrmPanel(
		not_null<Window::SessionController*> controller,
		const base::weak_ptr<Ui::Toast::Instance> &toast) {
	const auto strong = toast.get();
	if (!strong) {
		return;
	}
	// Its place is counted again on a resize, so it's checked each time.
	const auto widget = strong->widget();
	widget->geometryValue() | rpl::on_next([=](QRect geometry) {
		const auto i = Panels().find(controller);
		const auto parent = widget->parentWidget();
		if (i == end(Panels()) || !i->second->isVisible() || !parent) {
			return;
		}
		const auto skip = st::boxRowPadding.left() / 2;
		const auto left = i->second->mapToGlobal(QPoint()).x()
			- parent->mapToGlobal(QPoint()).x();
		const auto x = std::max(left - skip - geometry.width(), skip);
		if (x < geometry.x()) {
			widget->move(x, geometry.y());
		}
	}, widget->lifetime());
}

void CrmThreadHidden(
		not_null<Window::SessionController*> controller,
		MsgId rootId) {
	const auto i = Threads().find(controller);
	if (!rootId || i == end(Threads()) || i->second != rootId) {
		return; // Another thread is shown already.
	}
	i->second = MsgId();
	if (const auto j = Panels().find(controller); j != end(Panels())) {
		j->second->threadChanged();
	}
}

void CrmThreadShown(
		not_null<Window::SessionController*> controller,
		not_null<History*> history,
		MsgId rootId) {
	const auto id = IsOfficePeer(history->peer) ? rootId : MsgId();
	auto &threads = Threads();
	const auto i = threads.find(controller);
	if (i == end(threads)) {
		threads.emplace(controller, id);
		controller->lifetime().add([=] { Threads().remove(controller); });
	} else if (i->second == id) {
		return;
	} else {
		i->second = id;
	}
	if (const auto j = Panels().find(controller); j != end(Panels())) {
		j->second->threadChanged();
	}
}

} // namespace Calgram
