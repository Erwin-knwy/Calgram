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

// What Calgram shows by itself: CRM popups while its window isn't in
// front, "Log this call?" after a post, "A new Calgram is ready". Starts
// with the first call. Called when the CRM's live events connect (an empty
// kind) and for every event.
void DeskEvent(not_null<Main::Session*> session, const QString &kind);

// Main menu: "CRM popups", and "Update Calgram" when there is one.
void AddDeskMenuItems(
	not_null<Ui::VerticalLayout*> menu,
	not_null<Window::SessionController*> controller);

} // namespace Calgram
