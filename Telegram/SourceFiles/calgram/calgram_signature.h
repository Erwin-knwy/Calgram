/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#pragma once

// Only QtCore and OpenSSL here: tools/calgram_signature_test builds it alone.

#include <QtCore/QByteArray>
#include <QtCore/QString>

namespace Calgram {

// Whether the file at filePath is the update called `name`, signed with the
// office's key (tools/calgram_release.sh). The name, with its build number,
// is signed too, so an old update can't be passed off as a new one.
[[nodiscard]] bool UpdateSignatureGood(
	const QString &filePath,
	const QString &name,
	const QByteArray &signature,
	const QByteArray &publicKeyPem);

// The same with the office's own key.
[[nodiscard]] bool UpdateSignatureGood(
	const QString &filePath,
	const QString &name,
	const QByteArray &signature);

} // namespace Calgram
