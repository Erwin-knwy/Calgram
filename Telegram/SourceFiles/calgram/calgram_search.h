/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#pragma once

class PeerData;

namespace Dialogs {
class Key;
} // namespace Dialogs

namespace Ui {
class VerticalLayout;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Calgram {

// Our search of the office group (the CRM's POST /api/calgram/search):
// numbers in any format, words, filters, one result per thread with
// whose lead it is. Opens with the last search unless a query is given.
void ShowGroupSearch(
	not_null<Window::SessionController*> controller,
	const QString &query = QString());

// Telegram's search in the office group (Ctrl+F, the search button)
// opens ours instead. False when it isn't ours to handle.
[[nodiscard]] bool OpenOwnSearch(
	not_null<Window::SessionController*> controller,
	const Dialogs::Key &inChat,
	PeerData *searchFrom);

// Main menu: "Search the group", and for reviewers "Waiting for review (5)".
void AddSearchMenuItems(
	not_null<Ui::VerticalLayout*> menu,
	not_null<Window::SessionController*> controller);

} // namespace Calgram
