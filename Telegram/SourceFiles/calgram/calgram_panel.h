/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#pragma once

class History;

#include "base/weak_ptr.h"

namespace Ui::Toast {
class Instance;
} // namespace Ui::Toast

namespace Window {
class SectionMemento;
class SessionController;
} // namespace Window

namespace Calgram {

// The CRM in the window's right column. Remembered between launches, only
// for accounts that are in the office group.
[[nodiscard]] bool CrmPanelEnabled();
void SetCrmPanelEnabled(
	not_null<Window::SessionController*> controller,
	bool enabled);
[[nodiscard]] bool CrmPanelWanted(
	not_null<Window::SessionController*> controller);
[[nodiscard]] std::shared_ptr<Window::SectionMemento> CrmPanelMemento(
	not_null<Window::SessionController*> controller);

// It stays as it is when the chat changes, a new one would reload the CRM.
[[nodiscard]] bool IsCrmPanel(QWidget *section);

// A CRM app page, such as "/lead/12": in the panel, else in the browser.
void OpenInCrm(
	not_null<Window::SessionController*> controller,
	const QString &path);

// A toast is centered in the whole window, and the panel's browser covers
// what's under it: keeps the toast to the left of the panel.
void KeepOffCrmPanel(
	not_null<Window::SessionController*> controller,
	const base::weak_ptr<Ui::Toast::Instance> &toast);

// The thread shown in the chat, for the panel's "This thread".
void CrmThreadShown(
	not_null<Window::SessionController*> controller,
	not_null<History*> history,
	MsgId rootId);
void CrmThreadHidden(
	not_null<Window::SessionController*> controller,
	MsgId rootId);

} // namespace Calgram
