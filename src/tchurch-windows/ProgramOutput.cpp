// SPDX-License-Identifier: GPL-2.0-or-later
// A separate WASAPI render client copies the first program mix to an installed virtual cable.
// No device, driver or system-wide volume is changed.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmreg.h>
#include <wrl/client.h>
#include <obs.h>
#include <media-io/audio-io.h>
#include "ProgramOutput.hpp"
#include <algorithm>
#include <atomic>
#include <array>
#include <thread>
#include <mutex>
#include <cmath>
#include <cstring>

namespace tcwin {
using Microsoft::WRL::ComPtr;
QString defaultEndpoint()
{
	ComPtr<IMMDeviceEnumerator> devices;
	ComPtr<IMMDevice> current;
	if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
				    IID_PPV_ARGS(&devices))) ||
	    FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &current))) {
		return {};
	}
	LPWSTR id = nullptr;
	if (FAILED(current->GetId(&id))) {
		return {};
	}
	auto result = QString::fromWCharArray(id);
	CoTaskMemFree(id);
	return result;
}
struct ProgramOutput::State {
	std::atomic<Result> status{Result::Idle};
	std::atomic<bool> running{false};
	std::atomic<float> peak{0.f};
	std::array<float, 24000> buffer{};
	std::mutex lock;
	size_t queued = 0, position = 0;
	std::thread background;
	QString device;
	audio_t *engine = nullptr;
	static void samples(void *user, size_t, audio_data *frame)
	{
		auto &self = *static_cast<State *>(user);
		if (!frame || !frame->data[0]) {
			return;
		}
		const auto *data = reinterpret_cast<const float *>(frame->data[0]);
		const size_t count = size_t(frame->frames) * 2;
		float v = 0;
		for (size_t i = 0; i < count; ++i) {
			v = std::max(v, std::abs(data[i]));
		}
		self.peak.store(std::max(v, self.peak.load()));
		if (self.status != Result::Ready || count > self.buffer.size()) {
			return;
		}
		std::unique_lock<std::mutex> hold(self.lock, std::try_to_lock);
		if (!hold) {
			return;
		}
		if (count + self.queued > self.buffer.size()) {
			self.position = 0;
			self.queued = 0;
		}
		const auto offset = (self.position + self.queued) % self.buffer.size();
		const size_t first = std::min(count, self.buffer.size() - offset);
		std::copy_n(data, first, self.buffer.begin() + offset);
		std::copy_n(data + first, count - first, self.buffer.begin());
		self.queued += count;
	}
	bool render()
	{
		ComPtr<IMMDeviceEnumerator> devices;
		ComPtr<IMMDevice> output;
		ComPtr<IAudioClient> client;
		ComPtr<IAudioRenderClient> sink;
		const auto id = device.toStdWString();
		if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
					    IID_PPV_ARGS(&devices))) ||
		    FAILED(devices->GetDevice(id.c_str(), &output)) ||
		    FAILED(output->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr,
					    reinterpret_cast<void **>(client.GetAddressOf())))) {
			return false;
		}
		WAVEFORMATEX fmt{WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 48000 * 8, 8, 32, 0};
		const DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
		if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 600000, 0, &fmt, nullptr))) {
			return false;
		}
		UINT32 size = 0;
		if (FAILED(client->GetBufferSize(&size)) || FAILED(client->GetService(IID_PPV_ARGS(&sink))) ||
		    FAILED(client->Start())) {
			return false;
		}
		status = Result::Ready;
		while (running.load()) {
			UINT32 used = 0;
			if (FAILED(client->GetCurrentPadding(&used))) {
				return false;
			}
			if (used < size) {
				std::lock_guard<std::mutex> held(lock);
				auto frames = std::min(size - used, UINT32(queued / 2));
				if (frames) {
					BYTE *out = nullptr;
					if (FAILED(sink->GetBuffer(frames, &out))) {
						return false;
					}
					const size_t count = size_t(frames) * 2,
						     first = std::min(count, buffer.size() - position);
					std::memcpy(out, buffer.data() + position, first * sizeof(float));
					std::memcpy(out + first * sizeof(float), buffer.data(),
						    (count - first) * sizeof(float));
					position = (position + count) % buffer.size();
					queued -= count;
					if (FAILED(sink->ReleaseBuffer(frames, 0))) {
						return false;
					}
				}
			}
			Sleep(5);
		}
		client->Stop();
		return true;
	}
};
ProgramOutput::ProgramOutput() : state(std::make_unique<State>()) {}
ProgramOutput::~ProgramOutput()
{
	detach();
}
void ProgramOutput::attach()
{
	if (state->engine) {
		return;
	}
	auto *engine = obs_get_audio();
	audio_convert_info cfg{48000, AUDIO_FORMAT_FLOAT, SPEAKERS_STEREO, false};
	if (engine && audio_output_connect(engine, 0, &cfg, State::samples, state.get())) {
		state->engine = engine;
	}
}
void ProgramOutput::detach()
{
	stop();
	if (state->engine && obs_initialized() && obs_get_audio() == state->engine) {
		audio_output_disconnect(state->engine, 0, State::samples, state.get());
	}
	state->engine = nullptr;
}
void ProgramOutput::open(const QString &id)
{
	stop();
	attach();
	if (id.isEmpty() || !state->engine) {
		state->status = Result::Failed;
		return;
	}
	state->device = id;
	state->status = Result::Connecting;
	state->running = true;
	state->background = std::thread([self = state.get()] {
		HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		if (FAILED(hr) || !self->render()) {
			self->status = Result::Failed;
		}
		if (SUCCEEDED(hr)) {
			CoUninitialize();
		}
	});
}
void ProgramOutput::stop()
{
	state->running = false;
	if (state->background.joinable()) {
		state->background.join();
	}
	state->status = Result::Idle;
	state->device.clear();
	std::lock_guard<std::mutex> held(state->lock);
	state->queued = state->position = 0;
}
float ProgramOutput::meter()
{
	return state->peak.exchange(0.f);
}
ProgramOutput::Result ProgramOutput::stateOf() const
{
	return state->status.load();
}
QString ProgramOutput::endpoint() const
{
	return state->device;
}
} // namespace tcwin
