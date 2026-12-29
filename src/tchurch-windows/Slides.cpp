// SPDX-License-Identifier: GPL-2.0-or-later
// Windows owns PDF parsing. We keep a single rendered page in the worker.
#include <coroutine>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Data.Pdf.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <QDir>
#include <QJsonObject>
#include <QSaveFile>
#include <cmath>
#include <algorithm>

#include "WorkerResult.hpp"

int renderPdf(const QString &file, const QString &out, int number)
{
	using namespace winrt::Windows;
	try {
		winrt::init_apartment(winrt::apartment_type::multi_threaded);
		const auto input = Storage::StorageFile::GetFileFromPathAsync(
					   winrt::hstring(QDir::toNativeSeparators(file).toStdWString()))
					   .get();
		const auto document = Data::Pdf::PdfDocument::LoadFromFileAsync(input).get();
		const int pages = int(document.PageCount());
		if (number < 1 || number > pages) {
			return workerReply({{"error", "El número de página no está en este documento."}});
		}
		auto page = document.GetPage(unsigned(number - 1));
		const auto size = page.Size();
		if (!std::isfinite(size.Width) || !std::isfinite(size.Height) || size.Width < 1 || size.Height < 1) {
			return workerReply({{"error", "Tamaño de página incompatible."}});
		}
		auto scale = 2560.f / std::max(size.Width, size.Height);
		Data::Pdf::PdfPageRenderOptions options;
		options.DestinationWidth(std::max(1u, uint32_t(std::round(size.Width * scale))));
		options.DestinationHeight(std::max(1u, uint32_t(std::round(size.Height * scale))));
		Storage::Streams::InMemoryRandomAccessStream stream;
		page.RenderToStreamAsync(stream, options).get();
		page.Close();
		if (stream.Size() > 48 * 1024 * 1024 || stream.Size() < 8) {
			return workerReply({{"error", "La diapositiva no se pudo procesar."}});
		}
		Storage::Streams::DataReader reader(stream.GetInputStreamAt(0));
		const uint32_t bytes = uint32_t(stream.Size());
		if (reader.LoadAsync(bytes).get() != bytes) {
			return workerReply({{"error", "La página quedó incompleta."}});
		}
		QByteArray png(bytes, Qt::Uninitialized);
		auto *p = reinterpret_cast<uint8_t *>(png.data());
		reader.ReadBytes(winrt::array_view<uint8_t>(p, p + bytes));
		QSaveFile dest(out);
		if (!dest.open(QIODevice::WriteOnly) || dest.write(png) != png.size() || !dest.commit()) {
			return workerReply({{"error", "No se pudo guardar la vista de la página."}});
		}
		return workerReply({{"pagina", number}, {"paginas", pages}});
	} catch (const winrt::hresult_error &) {
		return workerReply({{"error", "PDF protegido o incompatible. Prueba una copia sin contraseña."}});
	}
}
