/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#include "calgram/calgram_crm.h"

#include "apiwrap.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"

#include <QtCore/QFile>
#include <QtCore/QJsonObject>
#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>
#include <QtGui/QDesktopServices>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#ifdef Q_OS_WIN
// Qt Network's DNS lookup, linked in with QNetworkAccessManager.
#pragma comment(lib, "dnsapi.lib")
#endif // Q_OS_WIN

namespace Calgram {
namespace {

constexpr auto kOfficeChannelId = uint64(1890609315);
constexpr auto kSignInMaxAge = crl::time(20 * 3600 * 1000); // CRM: 24 h
constexpr auto kTimeout = 15 * 1000;
constexpr auto kSilenceTimeout = 60 * 1000; // The CRM speaks every 25 s.

struct Pending {
	QString path;
	QByteArray body;
	Fn<void(int, QJsonDocument)> done;
	bool retried = false;
};

// Signs in with the bot web app's initData ("tma" header).
class Client final : public base::has_weak_ptr {
public:
	explicit Client(not_null<Main::Session*> session)
	: _session(session) {
	}

	void request(Pending pending) {
		if (_initData.isEmpty()
			|| crl::now() - _initDataAt > kSignInMaxAge) {
			_waiting.push_back(std::move(pending));
			if (!_signingIn) {
				signIn();
			}
			return;
		}
		send(std::move(pending));
	}

	// Always a fresh one: the CRM takes it for 24 hours.
	void initData(Fn<void(QString)> done) {
		_waitingInitData.push_back(std::move(done));
		if (!_signingIn) {
			signIn();
		}
	}

	void listen(Fn<void(QJsonObject)> event, Fn<void()> closed) {
		if (_initData.isEmpty()) {
			closed();
			return;
		}
		auto http = QNetworkRequest(
			QUrl(QString::fromLatin1(kCrmUrl) + u"/api/events"_q));
		http.setRawHeader("User-Agent", "Calgram");
		http.setRawHeader("Authorization", "tma " + _initData.toUtf8());
		http.setRawHeader("Accept", "text/event-stream");
		http.setRawHeader("Accept-Encoding", "identity");
		http.setTransferTimeout(kSilenceTimeout);
		const auto reply = _manager.get(http);
		const auto received = std::make_shared<QByteArray>();
		QObject::connect(reply, &QNetworkReply::readyRead, &_manager, [=] {
			received->append(reply->readAll());
			for (auto end = received->indexOf('\n')
				; end >= 0
				; end = received->indexOf('\n')) {
				const auto line = received->left(end).trimmed();
				received->remove(0, end + 1);
				if (line.startsWith("data: ")) {
					event(QJsonDocument::fromJson(line.mid(6)).object());
				}
			}
		});
		QObject::connect(reply, &QNetworkReply::finished, &_manager, [=] {
			reply->deleteLater();
			closed();
		});
	}

	void download(
			const QString &path,
			const QString &filePath,
			int64 size,
			Fn<void(bool)> done) {
		// Asks for something small first, so the sign-in is a good one.
		request({ .path = u"/api/calgram/download/info"_q, .done = [=](
				int status,
				QJsonDocument) {
			if (status == 200) {
				startDownload(path, filePath, size, done);
			} else {
				done(false);
			}
		} });
	}

private:
	void startDownload(
			const QString &path,
			const QString &filePath,
			int64 size,
			Fn<void(bool)> done) {
		const auto part = filePath + u".part"_q;
		const auto file = std::make_shared<QFile>(part);
		if (!file->open(QIODevice::WriteOnly)) {
			LOG(("Calgram: couldn't write %1.").arg(part));
			done(false);
			return;
		}
		auto http = QNetworkRequest(
			QUrl(QString::fromLatin1(kCrmUrl) + path));
		http.setRawHeader("User-Agent", "Calgram");
		http.setRawHeader("Authorization", "tma " + _initData.toUtf8());
		http.setTransferTimeout(kSilenceTimeout);
		const auto reply = _manager.get(http);
		QObject::connect(reply, &QNetworkReply::readyRead, &_manager, [=] {
			file->write(reply->readAll());
		});
		QObject::connect(reply, &QNetworkReply::finished, &_manager, [=] {
			reply->deleteLater();
			file->write(reply->readAll());
			const auto written = file->size();
			file->close();
			const auto status = reply->attribute(
				QNetworkRequest::HttpStatusCodeAttribute).toInt();
			const auto whole = (reply->error() == QNetworkReply::NoError)
				&& (status == 200)
				&& (written > 0)
				&& (!size || written == size)
				&& (file->error() == QFileDevice::NoError);
			if (whole) {
				QFile::remove(filePath);
			}
			const auto saved = whole && QFile::rename(part, filePath);
			if (!saved) {
				LOG(("Calgram: download %1 failed, %2, %3 bytes."
					).arg(path
					).arg(status
					).arg(written));
				QFile::remove(part);
			}
			done(saved);
		});
	}

	void send(Pending pending) {
		auto http = QNetworkRequest(
			QUrl(QString::fromLatin1(kCrmUrl) + pending.path));
		http.setRawHeader("User-Agent", "Calgram");
		http.setRawHeader("Authorization", "tma " + _initData.toUtf8());
		http.setTransferTimeout(kTimeout);
		const auto get = pending.body.isEmpty();
		if (!get) {
			http.setHeader(
				QNetworkRequest::ContentTypeHeader,
				u"application/json"_q);
		}
		const auto reply = get
			? _manager.get(http)
			: _manager.post(http, pending.body);
		QObject::connect(reply, &QNetworkReply::finished, &_manager, [=,
				pending = std::move(pending)]() mutable {
			reply->deleteLater();
			const auto status = reply->attribute(
				QNetworkRequest::HttpStatusCodeAttribute).toInt();
			if (status == 401 && !pending.retried) {
				_initData = QString();
				pending.retried = true;
				request(std::move(pending));
				return;
			} else if (status != 200) {
				LOG(("Calgram: CRM %1 answered %2."
					).arg(pending.path
					).arg(status));
			}
			pending.done(status, QJsonDocument::fromJson(reply->readAll()));
		});
	}

	void signedIn(const QString &initData) {
		_signingIn = false;
		_initData = initData;
		_initDataAt = crl::now();
		for (auto &pending : base::take(_waiting)) {
			send(std::move(pending));
		}
		for (const auto &done : base::take(_waitingInitData)) {
			done(initData);
		}
	}

	void signInFailed() {
		_signingIn = false;
		for (auto &pending : base::take(_waiting)) {
			pending.done(0, QJsonDocument());
		}
		for (const auto &done : base::take(_waitingInitData)) {
			done(QString());
		}
	}

	void signIn() {
		_signingIn = true;
		const auto username = u"CalRecycles_Bot"_q;
		if (const auto peer = _session->data().peerByUsername(username)) {
			if (const auto bot = peer->asUser()) {
				requestWebAppData(bot);
				return;
			}
		}
		_session->api().request(MTPcontacts_ResolveUsername(
			MTP_flags(MTPcontacts_ResolveUsername::Flag(0)),
			MTP_string(username),
			MTP_string()
		)).done(crl::guard(this, [=](const MTPcontacts_ResolvedPeer &result) {
			result.match([&](const MTPDcontacts_resolvedPeer &data) {
				_session->data().processUsers(data.vusers());
				_session->data().processChats(data.vchats());
			});
			const auto peer = _session->data().peerByUsername(username);
			if (const auto bot = peer ? peer->asUser() : nullptr) {
				requestWebAppData(bot);
			} else {
				signInFailed();
			}
		})).fail(crl::guard(this, [=](const MTP::Error &error) {
			LOG(("Calgram: bot resolve failed: %1").arg(error.type()));
			signInFailed();
		})).send();
	}

	void requestWebAppData(not_null<UserData*> bot) {
		_session->api().request(MTPmessages_RequestAppWebView(
			MTP_flags(MTPmessages_RequestAppWebView::Flag(0)),
			bot->input(),
			MTP_inputBotAppShortName(
				bot->inputUser(),
				MTP_string("CalRecycles_MiniApp")),
			MTP_string(),
			MTP_dataJSON(MTP_bytes(QByteArray())),
			MTP_string("tdesktop")
		)).done(crl::guard(this, [=](const MTPWebViewResult &result) {
			const auto url = QUrl(qs(result.data().vurl()));
			const auto data = QUrlQuery(
				url.fragment(QUrl::FullyEncoded)
			).queryItemValue(u"tgWebAppData"_q, QUrl::FullyDecoded);
			if (data.isEmpty()) {
				LOG(("Calgram: no tgWebAppData in the web app url."));
				signInFailed();
			} else {
				signedIn(data);
			}
		})).fail(crl::guard(this, [=](const MTP::Error &error) {
			LOG(("Calgram: web app sign-in failed: %1").arg(error.type()));
			signInFailed();
		})).send();
	}

	const not_null<Main::Session*> _session;
	QNetworkAccessManager _manager;
	std::vector<Pending> _waiting;
	std::vector<Fn<void(QString)>> _waitingInitData;
	QString _initData;
	crl::time _initDataAt = 0;
	bool _signingIn = false;

};

[[nodiscard]] Client &ClientFor(not_null<Main::Session*> session) {
	static auto All = base::flat_map<
		not_null<Main::Session*>,
		std::unique_ptr<Client>>();
	auto i = All.find(session);
	if (i == end(All)) {
		i = All.emplace(session, std::make_unique<Client>(session)).first;
		session->lifetime().add([=] { All.remove(session); });
	}
	return *i->second;
}

} // namespace

PeerId OfficePeerId() {
	return peerFromChannel(ChannelId(kOfficeChannelId));
}

bool IsOfficePeer(not_null<const PeerData*> peer) {
	return (peer->id == OfficePeerId());
}

bool IsOfficeChat(not_null<const HistoryItem*> item) {
	return IsOfficePeer(item->history()->peer);
}

void CrmRequest(
		not_null<Main::Session*> session,
		const QString &path,
		QByteArray body,
		Fn<void(int status, QJsonDocument json)> done) {
	ClientFor(session).request({
		.path = path,
		.body = std::move(body),
		.done = std::move(done),
	});
}

void CrmListen(
		not_null<Main::Session*> session,
		Fn<void(QJsonObject event)> event,
		Fn<void()> closed) {
	ClientFor(session).listen(std::move(event), std::move(closed));
}

void CrmDownload(
		not_null<Main::Session*> session,
		const QString &path,
		const QString &filePath,
		int64 size,
		Fn<void(bool saved)> done) {
	ClientFor(session).download(path, filePath, size, std::move(done));
}

void CrmInitData(
		not_null<Main::Session*> session,
		Fn<void(QString)> done) {
	ClientFor(session).initData(std::move(done));
}

QString CrmError(int status, const QJsonDocument &json) {
	const auto detail = json.object().value(u"detail"_q).toString();
	return !detail.isEmpty()
		? detail
		: (status == 0)
		? u"Couldn't reach the CRM. Try again in a minute."_q
		: u"The CRM said no (%1)."_q.arg(status);
}

void OpenCrmPage(const QString &path) {
	QDesktopServices::openUrl(QUrl(QString::fromLatin1(kCrmUrl) + path));
}

} // namespace Calgram
