// SPDX-License-Identifier: GPL-2.0-or-later
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincred.h>
#include "Account.hpp"

namespace tcwin {
namespace {
std::wstring target(const QString &name)
{
	return ("TchurchStudioBroadcast/" + name).toStdWString();
}
} // namespace
QByteArray secret(const QString &name)
{
	PCREDENTIALW record = nullptr;
	if (!CredReadW(target(name).c_str(), CRED_TYPE_GENERIC, 0, &record)) {
		return {};
	}
	QByteArray data(reinterpret_cast<const char *>(record->CredentialBlob), qsizetype(record->CredentialBlobSize));
	SecureZeroMemory(record->CredentialBlob, record->CredentialBlobSize);
	CredFree(record);
	return data;
}
bool setSecret(const QString &name, const QByteArray &value)
{
	auto key = target(name);
	if (value.isEmpty()) {
		return CredDeleteW(key.c_str(), CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
	}
	if (value.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE) {
		return false;
	}
	CREDENTIALW entry{};
	entry.Type = CRED_TYPE_GENERIC;
	entry.TargetName = key.data();
	entry.Persist = CRED_PERSIST_LOCAL_MACHINE;
	entry.CredentialBlobSize = DWORD(value.size());
	entry.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char *>(value.constData()));
	return CredWriteW(&entry, 0) != FALSE;
}
} // namespace tcwin
