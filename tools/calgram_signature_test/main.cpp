// Checks a zip made by tools/calgram_release.sh the way Calgram does:
//   calgram_signature_test <Calgram-50-abc1234.zip> [public key .pem]
#include "calgram/calgram_signature.h"

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <cstdio>

int main(int argc, char *argv[]) {
	const auto read = [](const QString &path) {
		auto file = QFile(path);
		return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
	};
	if (argc < 2) {
		return 2;
	}
	const auto path = QString::fromLocal8Bit(argv[1]);
	const auto name = QFileInfo(path).fileName();
	const auto signature = QByteArray::fromBase64(read(path + ".sig"));
	const auto good = (argc > 2)
		? Calgram::UpdateSignatureGood(path, name, signature, read(argv[2]))
		: Calgram::UpdateSignatureGood(path, name, signature);
	std::puts(good ? "good" : "BAD");
	return good ? 0 : 1;
}
