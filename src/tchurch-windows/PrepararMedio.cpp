// SPDX-License-Identifier: GPL-2.0-or-later
// Runs once per file. It has no access to the live scene or OBS outputs.
#include <QCoreApplication>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonObject>
#include <QJsonDocument>
#include <QDir>
#include <QSaveFile>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/display.h>
#include <libswscale/swscale.h>
}

#include "WorkerResult.hpp"
#ifdef _WIN32
#include <windows.h>
static HANDLE replyPipe = INVALID_HANDLE_VALUE;
#endif
int renderPdf(const QString &, const QString &, int);
int encodeClip(const QString &, const QString &, qint64, qint64, int);
int inspectClip(const QString &, const QString &, qint64);
int makeClip(const QString &, const QString &, qint64, qint64);
int workerReply(const QJsonObject &data)
{
	const auto bytes = QJsonDocument(data).toJson(QJsonDocument::Compact) + '\n';
#ifdef _WIN32
	const HANDLE pipe = replyPipe != INVALID_HANDLE_VALUE ? replyPipe : GetStdHandle(STD_OUTPUT_HANDLE);
	DWORD offset = 0;
	while (offset < DWORD(bytes.size())) {
		DWORD sent = 0;
		if (!WriteFile(pipe, bytes.constData() + offset, DWORD(bytes.size()) - offset, &sent, nullptr) ||
		    !sent) {
			return 2;
		}
		offset += sent;
	}
#else
	if (fwrite(bytes.constData(), 1, size_t(bytes.size()), stdout) != size_t(bytes.size()) || fflush(stdout) != 0) {
		return 2;
	}
#endif
	return data.contains("error") ? 1 : 0;
}
namespace {
int fail(const QString &why)
{
	return workerReply({{"error", why}});
}
bool saveImage(const QImage &img, const QString &out)
{
	QSaveFile f(out);
	return f.open(QIODevice::WriteOnly) && img.save(&f, "PNG") && f.commit();
}
struct Decoder {
	AVFormatContext *input = nullptr;
	AVCodecContext *decoder = nullptr;
	AVPacket *packet = av_packet_alloc();
	AVFrame *frame = av_frame_alloc();
	~Decoder()
	{
		av_frame_free(&frame);
		av_packet_free(&packet);
		avcodec_free_context(&decoder);
		avformat_close_input(&input);
	}
	bool openStream(int index)
	{
		auto *params = input->streams[index]->codecpar;
		auto *codec = avcodec_find_decoder(params->codec_id);
		if (!codec || !(decoder = avcodec_alloc_context3(codec))) {
			return false;
		}
		if (avcodec_parameters_to_context(decoder, params) < 0) {
			return false;
		}
		decoder->thread_count = 1;
		decoder->max_pixels = 64000000;
		return avcodec_open2(decoder, codec, nullptr) >= 0;
	}
	bool decodeFirst(int index)
	{
		if (!frame || !packet || !openStream(index)) {
			return false;
		}
		for (int i = 0; i < 2048; i++) {
			const bool eof = av_read_frame(input, packet) < 0;
			if (!eof && packet->stream_index != index) {
				av_packet_unref(packet);
				continue;
			}
			const int sent = avcodec_send_packet(decoder, eof ? nullptr : packet);
			av_packet_unref(packet);
			if (sent >= 0 && avcodec_receive_frame(decoder, frame) == 0) {
				return true;
			}
			if (eof) {
				break;
			}
		}
		return false;
	}
	bool thumb(const QString &out, int limit) const
	{
		int w = frame->width, h = frame->height;
		if (w <= 0 || h <= 0 || int64_t(w) * h > 64000000) {
			return false;
		}
		const double scale = std::min(1., double(limit) / std::max(w, h));
		const int x = std::max(1, int(w * scale)), y = std::max(1, int(h * scale));
		SwsContext *s = sws_getContext(w, h, AVPixelFormat(frame->format), x, y, AV_PIX_FMT_RGBA, SWS_BILINEAR,
					       nullptr, nullptr, nullptr);
		if (!s) {
			return false;
		}
		const int line = (4 * x + 63) & ~63;
		std::vector<uint8_t> rgba(size_t(line) * (y + 1));
		uint8_t *pixels[] = {rgba.data(), nullptr, nullptr, nullptr};
		int stride[] = {line, 0, 0, 0};
		bool ok = sws_scale(s, frame->data, frame->linesize, 0, h, pixels, stride) == y;
		sws_freeContext(s);
		return ok && saveImage(QImage(rgba.data(), x, y, line, QImage::Format_RGBA8888), out);
	}
};
int media(const QString &path, const QString &out, bool photo)
{
	if (photo) {
		QImageReader reader(path);
		reader.setAutoTransform(true);
		auto size = reader.size();
		if (size.isValid() && qint64(size.width()) * size.height() <= 64000000) {
			if (std::max(size.width(), size.height()) > 3840) {
				reader.setScaledSize(size.scaled(3840, 3840, Qt::KeepAspectRatio));
			}
			const auto image = reader.read();
			if (!image.isNull() && saveImage(image, out)) {
				return workerReply({{"tipo", "imagen"},
						    {"w", image.width()},
						    {"h", image.height()},
						    {"fija", reader.supportsAnimation()}});
			}
		}
	}
	av_log_set_level(AV_LOG_QUIET);
	Decoder d;
	AVDictionary *opt = nullptr;
	av_dict_set(&opt, "protocol_whitelist", "file", 0);
	av_dict_set(&opt, "format_whitelist",
		    photo ? "image2,png_pipe,jpeg_pipe,webp_pipe,tiff_pipe,bmp_pipe,gif,mov,mp4,m4a,3gp,3g2,mj2"
			  : "mov,mp4,m4a,3gp,3g2,mj2,matroska,webm,avi,mpeg,mpegts,mp3,wav,flac,aac,aiff,ogg,asf,caf",
		    0);
	av_dict_set(&opt, "analyzeduration", "4000000", 0);
	av_dict_set(&opt, "probesize", "5000000", 0);
	int opened = avformat_open_input(&d.input, path.toUtf8().constData(), nullptr, &opt);
	av_dict_free(&opt);
	if (opened < 0 || avformat_find_stream_info(d.input, nullptr) < 0) {
		return fail("Archivo dañado o formato no compatible.");
	}
	int v = -1, a = -1;
	for (unsigned int i = 0; i < d.input->nb_streams; i++) {
		auto *s = d.input->streams[i];
		if (s->disposition & AV_DISPOSITION_ATTACHED_PIC) {
			continue;
		}
		if (s->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && v < 0) {
			v = i;
		}
		if (s->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && a < 0) {
			a = i;
		}
	}
	if (v < 0 && a < 0) {
		return fail("Sin una pista de audio o video.");
	}
	const int primary = v >= 0 ? v : a;
	auto *st = d.input->streams[primary];
	int64_t ms = d.input->duration > 0 ? d.input->duration / 1000 : 0;
	if (ms <= 0 && st->duration > 0) {
		ms = av_rescale_q(st->duration, st->time_base, AVRational{1, 1000});
	}
	if (!d.decodeFirst(primary)) {
		return fail("No se puede decodificar esta pista.");
	}
	if (v < 0) {
		return workerReply({{"tipo", "audio"},
				    {"ms", qint64(ms)},
				    {"hz", d.frame->sample_rate},
				    {"canales", d.frame->ch_layout.nb_channels}});
	}
	if (!d.thumb(out, photo ? 3840 : 320)) {
		return fail("No pude preparar la miniatura.");
	}
	int rotation = 0;
	auto *side = av_packet_side_data_get(st->codecpar->coded_side_data, st->codecpar->nb_coded_side_data,
					     AV_PKT_DATA_DISPLAYMATRIX);
	if (side && side->size >= 9 * sizeof(int32_t)) {
		auto angle = -av_display_rotation_get((const int32_t *)side->data);
		if (std::isfinite(angle)) {
			rotation = int(std::round(angle / 90.0)) * 90;
		}
	}
	int w = d.frame->width, h = d.frame->height;
	if (std::abs(rotation) % 180 == 90) {
		std::swap(w, h);
	}
	return workerReply({{"tipo", photo ? "imagen" : "video"},
			    {"w", w},
			    {"h", h},
			    {"giro", rotation},
			    {"ms", qint64(ms)},
			    {"audio", a >= 0}});
}
} // namespace
int main(int argc, char **argv)
{
#ifdef _WIN32
	auto process = GetCurrentProcess();
	if (!DuplicateHandle(process, GetStdHandle(STD_OUTPUT_HANDLE), process, &replyPipe, 0, FALSE,
			     DUPLICATE_SAME_ACCESS)) {
		replyPipe = INVALID_HANDLE_VALUE;
	}
	struct ClosePipe {
		~ClosePipe()
		{
			if (replyPipe != INVALID_HANDLE_VALUE) {
				CloseHandle(replyPipe);
			}
		}
	} closePipe;
#endif
	QCoreApplication app(argc, argv);
	auto args = app.arguments();
	if (args.size() < 4) {
		return 2;
	}
	QFileInfo in(args.at(1)), out(args.at(2));
	if (!in.isAbsolute() || !in.isFile() || !in.isReadable() || in.size() <= 0 || !out.isAbsolute() ||
	    out.exists() || QDir::fromNativeSeparators(in.absoluteFilePath()).startsWith("//") ||
	    QDir::fromNativeSeparators(out.absoluteFilePath()).startsWith("//")) {
		return fail("Vuelve a elegir un archivo local disponible.");
	}
	const auto &mode = args[3];
	if (mode == "pdf") {
		return renderPdf(in.absoluteFilePath(), out.absoluteFilePath(), args.value(4).toInt());
	}
	if (mode == "encode" && args.size() == 7) {
		return encodeClip(in.absoluteFilePath(), out.absoluteFilePath(), args[4].toLongLong(),
				  args[5].toLongLong(), args[6].toInt());
	}
	if (mode == "frame" && args.size() == 5) {
		return inspectClip(in.absoluteFilePath(), out.absoluteFilePath(), args[4].toLongLong());
	}
	if (mode == "clip" && args.size() == 6) {
		return makeClip(in.absoluteFilePath(), out.absoluteFilePath(), args[4].toLongLong(),
				args[5].toLongLong());
	}
	if (mode != "imagen" && mode != "av") {
		return 2;
	}
	return media(in.absoluteFilePath(), out.absoluteFilePath(), mode == "imagen");
}
