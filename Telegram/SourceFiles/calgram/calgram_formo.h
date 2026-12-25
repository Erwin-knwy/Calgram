/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#pragma once

class History;

namespace Ui {
class InputField;
} // namespace Ui

namespace Calgram {

// Typing #For_MO in the office group's message field puts the whole format
// under it, filled in from the CRM: the lead whose number is in the
// message, or the lead of the thread. A number typed later fills what's
// still blank. The agent edits it and sends it, nothing goes out by itself.
void FillForMo(
	not_null<Ui::InputField*> field,
	Fn<History*()> history,
	Fn<MsgId()> replyTo);

} // namespace Calgram
