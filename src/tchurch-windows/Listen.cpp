// SPDX-License-Identifier: GPL-2.0-or-later
// Isolated recognition process. Receives only mono PCM from the selected microphone.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cstdlib>
#include <fcntl.h>
#include <io.h>
#include <array>
#include <string>
#include <algorithm>

namespace {
void send(const char *line)
{
	if (line) {
		for (const char *c = line; *c; ++c) {
			putchar((*c == '\n' || *c == '\r') ? ' ' : *c);
		}
		putchar('\n');
		fflush(stdout);
	}
}
} // namespace

int main(int argc, char **argv)
{
	const bool check = argc == 2 && !std::strcmp(argv[1], "--check");
	if (argc != 2) {
		return 2;
	}
	const int rate = check ? 48000 : std::atoi(argv[1]);
	if (rate < 8000 || rate > 192000) {
		return 2;
	}
	_setmode(_fileno(stdin), _O_BINARY);
	std::array<wchar_t, 32768> folder{};
	const auto len = GetModuleFileNameW(nullptr, folder.data(), DWORD(folder.size()));
	if (!len || len >= folder.size()) {
		return 3;
	}
	auto *slash = std::wcsrchr(folder.data(), L'\\');
	if (!slash) {
		return 3;
	}
	*slash = L'\0';
	if (!SetCurrentDirectoryW(folder.data())) {
		return 3;
	}
	const auto path = std::wstring(folder.data()) + L"\\libvosk.dll";
	auto lib =
		LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
	if (!lib) {
		return 4;
	}
#define VOSK_ENTRY(func, type) auto func = reinterpret_cast<type>(GetProcAddress(lib, #func)); if (!func) return 5
	VOSK_ENTRY(vosk_set_log_level, void (*)(int));
	VOSK_ENTRY(vosk_model_new, void *(*)(const char *));
	VOSK_ENTRY(vosk_model_free, void (*)(void *));
	VOSK_ENTRY(vosk_recognizer_new, void *(*)(void *, float));
	VOSK_ENTRY(vosk_recognizer_free, void (*)(void *));
	VOSK_ENTRY(vosk_recognizer_accept_waveform, int (*)(void *, const char *, int));
	VOSK_ENTRY(vosk_recognizer_result, const char *(*)(void *));
	VOSK_ENTRY(vosk_recognizer_partial_result, const char *(*)(void *));
#undef VOSK_ENTRY
	vosk_set_log_level(-1);
	auto *model = vosk_model_new("es");
	if (!model) {
		return 6;
	}
	auto *recognizer = vosk_recognizer_new(model, float(rate));
	if (!recognizer) {
		vosk_model_free(model);
		return 7;
	}
	send("{\"ready\":true}");
	std::string prev;
	std::array<char, 4096> samples{};
	int status = 0;
	for (int block = 0;; ++block) {
		if (check && block >= 24) {
			break;
		}
		const size_t n = check ? samples.size() : fread(samples.data(), 1, samples.size(), stdin);
		if (n == 0) {
			break;
		}
		const int result = vosk_recognizer_accept_waveform(recognizer, samples.data(), int(n));
		if (result < 0) {
			status = 8;
			break;
		}
		if (result) {
			send(vosk_recognizer_result(recognizer));
			prev.clear();
		} else if (block % 3 == 0) {
			const char *partial = vosk_recognizer_partial_result(recognizer);
			if (partial && prev != partial) {
				prev = partial;
				send(partial);
			}
		}
	}
	vosk_recognizer_free(recognizer);
	vosk_model_free(model);
	FreeLibrary(lib);
	return status;
}
