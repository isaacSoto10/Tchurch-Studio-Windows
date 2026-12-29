// SPDX-License-Identifier: GPL-2.0-or-later
// Single-room Social Stream Ninja transport. Room names only arrive on stdin.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <array>
#include <string>
#include <thread>
#include <atomic>
#include <mutex>
#include <fcntl.h>
#include <io.h>

namespace {
struct Handle {
	HINTERNET h;
	~Handle()
	{
		if (h) {
			WinHttpCloseHandle(h);
		}
	}
};
std::mutex writeLock;
void report(const char *type, const std::string &value = {})
{
	std::lock_guard<std::mutex> lock(writeLock);
	printf("%s %s\n", type, value.c_str());
	fflush(stdout);
}
bool sendData(HINTERNET socket, const std::string &s)
{
	return WinHttpWebSocketSend(socket, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, const_cast<char *>(s.data()),
				    DWORD(s.size())) == NO_ERROR;
}
void receive(HINTERNET socket)
{
	std::array<char, 16384> bytes{};
	std::string message;
	for (;;) {
		DWORD n = 0;
		WINHTTP_WEB_SOCKET_BUFFER_TYPE kind{};
		auto error = WinHttpWebSocketReceive(socket, bytes.data(), DWORD(bytes.size()), &n, &kind);
		if (error != NO_ERROR || kind == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
			break;
		}
		if (kind != WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE &&
		    kind != WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) {
			continue;
		}
		if (message.size() + n > 512 * 1024) {
			break;
		}
		for (DWORD i = 0; i < n; ++i) {
			char c = bytes[i];
			message.push_back(c == '\n' || c == '\r' || !c ? ' ' : c);
		}
		if (kind == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) {
			report("packet", message);
			message.clear();
		}
	}
	report("closed");
	// The main thread may be blocked in stdin. This worker does not own application state.
	std::_Exit(0);
}
} // namespace
int main()
{
	_setmode(_fileno(stdin), _O_BINARY);
	_setmode(_fileno(stdout), _O_BINARY);
	std::array<char, 4096> buf{};
	if (!fgets(buf.data(), int(buf.size()), stdin)) {
		return 1;
	}
	std::string room(buf.data(), std::strcspn(buf.data(), "\r\n"));
	if (room.size() < 3 || room.size() > 128 ||
	    room.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") !=
		    std::string::npos) {
		return 1;
	}
	Handle session{WinHttpOpen(L"TchurchStudio/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
				   WINHTTP_NO_PROXY_BYPASS, 0)};
	if (!session.h) {
		return 2;
	}
	WinHttpSetTimeouts(session.h, 9000, 10000, 10000, 45000);
	Handle connect{WinHttpConnect(session.h, L"io.socialstream.ninja", INTERNET_DEFAULT_HTTPS_PORT, 0)};
	if (!connect.h) {
		return 3;
	}
	Handle request{WinHttpOpenRequest(connect.h, L"GET", L"/extension", nullptr, WINHTTP_NO_REFERER,
					  WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
	DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
	if (!request.h || !WinHttpSetOption(request.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy)) ||
	    !WinHttpSetOption(request.h, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0) ||
	    !WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
	    !WinHttpReceiveResponse(request.h, nullptr)) {
		return 4;
	}
	Handle channel{WinHttpWebSocketCompleteUpgrade(request.h, 0)};
	if (!channel.h) {
		return 5;
	}
	WinHttpCloseHandle(request.h);
	request.h = nullptr;
	if (!sendData(channel.h, "{\"join\":\"" + room + "\",\"in\":4,\"out\":1}")) {
		return 6;
	}
	room.clear();
	report("connected");
	std::thread(receive, channel.h).detach();
	while (fgets(buf.data(), int(buf.size()), stdin)) {
		if (!std::strchr(buf.data(), '\n')) {
			break;
		}
		std::string line(buf.data(), std::strcspn(buf.data(), "\r\n"));
		if (line.empty()) {
			break;
		}
		if (!sendData(channel.h, line)) {
			report("error");
			break;
		}
		report("routed");
	}
	std::_Exit(0);
}
