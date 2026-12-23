/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#pragma once

#include "data/data_peer_id.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

class HistoryItem;
class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Calgram {

inline constexpr auto kCrmUrl = "https://app.fruhlingswolke2.com/crm";

[[nodiscard]] PeerId OfficePeerId();
[[nodiscard]] bool IsOfficePeer(not_null<const PeerData*> peer);
[[nodiscard]] bool IsOfficeChat(not_null<const HistoryItem*> item);

// Calls the CRM's API as the signed-in Telegram user. An empty body means
// GET. status is 0 when there was no answer; json is the answer's body,
// errors included ({"detail": "..."}).
void CrmRequest(
	not_null<Main::Session*> session,
	const QString &path,
	QByteArray body,
	Fn<void(int status, QJsonDocument json)> done);

// The CRM's live events, such as {"kind": "me"} when this agent's look
// changed. `event` runs for each one until the connection ends, then
// `closed` (also when it never opened). Signs in with what CrmRequest got,
// so make a request first.
void CrmListen(
	not_null<Main::Session*> session,
	Fn<void(QJsonObject event)> event,
	Fn<void()> closed);

// Saves a file from the CRM to filePath. done(false) if it didn't arrive
// whole; then nothing is left there. size 0: not checked.
void CrmDownload(
	not_null<Main::Session*> session,
	const QString &path,
	const QString &filePath,
	int64 size,
	Fn<void(bool saved)> done);

// The Telegram-signed sign-in itself, for the CRM panel. Empty if it
// failed.
void CrmInitData(
	not_null<Main::Session*> session,
	Fn<void(QString)> done);

// Opens a CRM page, such as "/app/lead/12", in the browser.
void OpenCrmPage(const QString &path);

// The CRM's error text from an answer, or a fallback.
[[nodiscard]] QString CrmError(int status, const QJsonDocument &json);

} // namespace Calgram
