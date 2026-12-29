/*
This file is part of Calgram, a build of Telegram Desktop.
See CALGRAM.md.
*/
#include "calgram/calgram_signature.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QFile>

#include <memory>

extern "C" {
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
} // extern "C"

namespace Calgram {
namespace {

// The public half; the private one is only on Erwin's Mac.
constexpr auto kUpdateKey = "-----BEGIN PUBLIC KEY-----\n"
	"MCowBQYDK2VwAyEAzg4JnmC0/TFux7p8ocg72fbbEZ8hpGX/Ot2saQY4R44=\n"
	"-----END PUBLIC KEY-----\n";

} // namespace

bool UpdateSignatureGood(
		const QString &filePath,
		const QString &name,
		const QByteArray &signature,
		const QByteArray &publicKeyPem) {
	if (signature.size() != 64) {
		return false;
	}
	auto file = QFile(filePath);
	auto hash = QCryptographicHash(QCryptographicHash::Sha256);
	if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) {
		return false;
	}
	const auto message = QByteArray("Calgram update\n")
		+ name.toUtf8()
		+ '\n'
		+ hash.result().toHex()
		+ '\n';

	const auto bio = std::unique_ptr<BIO, decltype(&BIO_free)>(
		BIO_new_mem_buf(publicKeyPem.constData(), int(publicKeyPem.size())),
		&BIO_free);
	if (!bio) {
		return false;
	}
	const auto key = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>(
		PEM_read_bio_PUBKEY(bio.get(), nullptr, nullptr, nullptr),
		&EVP_PKEY_free);
	const auto context = std::unique_ptr<
		EVP_MD_CTX,
		decltype(&EVP_MD_CTX_free)>(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
	return key
		&& context
		&& (EVP_PKEY_id(key.get()) == EVP_PKEY_ED25519)
		&& (EVP_DigestVerifyInit(
			context.get(),
			nullptr,
			nullptr,
			nullptr,
			key.get()) == 1)
		&& (EVP_DigestVerify(
			context.get(),
			reinterpret_cast<const unsigned char*>(signature.constData()),
			size_t(signature.size()),
			reinterpret_cast<const unsigned char*>(message.constData()),
			size_t(message.size())) == 1);
}

bool UpdateSignatureGood(
		const QString &filePath,
		const QString &name,
		const QByteArray &signature) {
	return UpdateSignatureGood(filePath, name, signature, kUpdateKey);
}

} // namespace Calgram
