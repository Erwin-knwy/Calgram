/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#pragma once

namespace Main {
class Session;
} // namespace Main

namespace Ui {
class VerticalLayout;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Calgram {

// From now on the whole window wears the agent's look in the CRM: its
// colors, chat wallpaper, Light or Dark and accent. The CRM makes the theme
// file (GET /api/calgram/theme) and says at once when the look changes, so
// a new look there needs no new Calgram. No CRM login: Telegram's own theme
// stays.
void FollowCrmTheme(not_null<Main::Session*> session);

// Once the CRM has given this account a theme, Telegram's own theme settings
// are hidden: they would be undone at the next change.
[[nodiscard]] bool HasCrmTheme(Window::SessionController *controller);

// Main menu "Look": picking one changes it in the CRM, and so here.
void AddLookMenuItem(
	not_null<Ui::VerticalLayout*> menu,
	not_null<Window::SessionController*> controller);

// The main menu's Night mode is the CRM's Light or Dark. CrmDark is empty,
// and SetCrmDark false, for an account without a CRM theme; `failed` runs
// if the CRM didn't take it.
[[nodiscard]] std::optional<bool> CrmDark(
	not_null<Window::SessionController*> controller);
bool SetCrmDark(
	not_null<Window::SessionController*> controller,
	bool dark,
	Fn<void()> failed);

} // namespace Calgram
