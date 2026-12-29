// SPDX-License-Identifier: GPL-2.0-or-later
// Suggest a crop from the largest face. No identity, image or biometric data is stored.
#include <coroutine>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.FaceAnalysis.h>
#include <QImage>
#include <algorithm>
#include <vector>
#include <cstring>

int detectSubject(const QImage &source)
{
	using namespace winrt::Windows;
	using namespace winrt::Windows::Graphics::Imaging;
	using namespace winrt::Windows::Media::FaceAnalysis;
	try {
		winrt::init_apartment(winrt::apartment_type::multi_threaded);
		if (!FaceDetector::IsSupported() ||
		    !FaceDetector::IsBitmapPixelFormatSupported(BitmapPixelFormat::Gray8)) {
			return -1;
		}
		const auto pixels = source.convertToFormat(QImage::Format_Grayscale8);
		if (pixels.isNull()) {
			return -1;
		}
		std::vector<uint8_t> bytes(size_t(pixels.width()) * pixels.height());
		for (int y = 0; y < pixels.height(); ++y) {
			std::memcpy(bytes.data() + size_t(y) * pixels.width(), pixels.constScanLine(y), pixels.width());
		}
		Storage::Streams::DataWriter writer;
		writer.WriteBytes(winrt::array_view<const uint8_t>(bytes.data(), bytes.data() + bytes.size()));
		auto bitmap = SoftwareBitmap::CreateCopyFromBuffer(writer.DetachBuffer(), BitmapPixelFormat::Gray8,
								   pixels.width(), pixels.height(),
								   BitmapAlphaMode::Ignore);
		auto detector = FaceDetector::CreateAsync().get();
		auto found = detector.DetectFacesAsync(bitmap).get();
		uint64_t area = 0;
		int focus = -1;
		for (auto face : found) {
			auto box = face.FaceBox();
			auto size = uint64_t(box.Width) * box.Height;
			if (size > area) {
				area = size;
				focus = int((box.X + box.Width / 2) * 100 / unsigned(pixels.width()));
			}
		}
		bitmap.Close();
		return std::clamp(focus, -1, 100);
	} catch (const winrt::hresult_error &) {
		return -1;
	}
}
