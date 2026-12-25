/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#pragma once

class HistoryItem;

namespace Ui {
class PopupMenu;
class VerticalLayout;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Calgram {

// The CRM's everyday work on an office group message: log a call, status
// and note on the user's own lead, #email and #text requests, confirming
// a pick-up, a received call for a colleague, a #For_MO with the lead's
// details. Posts are only typed.
void FillLeadActions(
	not_null<Ui::PopupMenu*> menu,
	not_null<Window::SessionController*> controller,
	not_null<HistoryItem*> item);

struct CallResult {
	QString key;
	QString label;
};

// A small bar: "Log this call on Bella Hotel?  Voicemail · Interested ·
// Other". Only a click logs it.
void OfferCallLog(
	not_null<Window::SessionController*> controller,
	MsgId messageId,
	int64 leadId,
	const QString &business,
	const std::vector<CallResult> &results);

// Main menu: "Follow-ups due (3)".
void AddFollowUpsItem(
	not_null<Ui::VerticalLayout*> menu,
	not_null<Window::SessionController*> controller);

} // namespace Calgram
