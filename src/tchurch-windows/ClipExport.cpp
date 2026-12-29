// SPDX-License-Identifier: GPL-2.0-or-later
// A separate process decodes only the selected segment and never modifies the master recording.
#include <QString>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>
#include <vector>
#include <algorithm>
#include <cstdint>
#include <cmath>
#include <memory>
#include <array>
#include <cstdio>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/opt.h>
#include <libavutil/imgutils.h>
#include <libavutil/audio_fifo.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
}

int detectSubject(const QImage &image);

namespace {
constexpr AVRational micros{1, 1000000};
struct Frame {
	AVFrame *p = av_frame_alloc();
	~Frame() { av_frame_free(&p); }
	Frame() = default;
	Frame(const Frame &) = delete;
	Frame &operator=(const Frame &) = delete;
};
struct Track {
	AVCodecContext *input = nullptr, *enc = nullptr;
	AVStream *source = nullptr, *sink = nullptr;
	int index = -1;
	int64_t lastPts = AV_NOPTS_VALUE;
	bool ended = false;
	Frame decoded;
	AVPacket *packet = av_packet_alloc();
	~Track()
	{
		avcodec_free_context(&input);
		avcodec_free_context(&enc);
		av_packet_free(&packet);
	}
	bool decoder(AVFormatContext *file, AVMediaType kind)
	{
		index = av_find_best_stream(file, kind, -1, -1, nullptr, 0);
		if (index < 0) {
			return kind == AVMEDIA_TYPE_AUDIO;
		}
		source = file->streams[index];
		const auto *codec = avcodec_find_decoder(source->codecpar->codec_id);
		if (!codec || !packet || !decoded.p) {
			return false;
		}
		input = avcodec_alloc_context3(codec);
		if (!input || avcodec_parameters_to_context(input, source->codecpar) < 0) {
			return false;
		}
		input->thread_count = 2;
		input->max_pixels = 64000000;
		return avcodec_open2(input, codec, nullptr) >= 0;
	}
	bool encoder(AVFormatContext *out)
	{
		if (!enc) {
			return false;
		}
		if (out->oformat->flags & AVFMT_GLOBALHEADER) {
			enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
		}
		if (avcodec_open2(enc, enc->codec, nullptr) < 0) {
			return false;
		}
		sink = avformat_new_stream(out, nullptr);
		if (!sink || avcodec_parameters_from_context(sink->codecpar, enc) < 0) {
			return false;
		}
		sink->time_base = enc->time_base;
		return true;
	}
	bool encode(AVFormatContext *out, AVFrame *frame)
	{
		if (avcodec_send_frame(enc, frame) < 0) {
			return false;
		}
		int ret = 0;
		while ((ret = avcodec_receive_packet(enc, packet)) >= 0) {
			av_packet_rescale_ts(packet, enc->time_base, sink->time_base);
			packet->stream_index = sink->index;
			packet->pos = -1;
			if (av_interleaved_write_frame(out, packet) < 0) {
				return false;
			}
		}
		return ret == AVERROR(EAGAIN) || ret == AVERROR_EOF;
	}
};

struct Transcode {
	AVFormatContext *file = nullptr, *out = nullptr;
	AVPacket *packet = av_packet_alloc();
	SwsContext *scale = nullptr;
	SwrContext *swr = nullptr;
	AVAudioFifo *fifo = nullptr;
	Frame output, converted, chunk;
	Track video, sound;
	int64_t first = 0, last = 0, origin = 0, frames = 0, offset = 0;
	int focus = 50;
	bool vertical = false;
	~Transcode()
	{
		if (out) {
			if (out->pb) {
				avio_closep(&out->pb);
			}
			avformat_free_context(out);
		}
		avformat_close_input(&file);
		av_packet_free(&packet);
		sws_freeContext(scale);
		swr_free(&swr);
		av_audio_fifo_free(fifo);
	}
	bool open(const QString &path, bool withAudio = true)
	{
		AVDictionary *opts = nullptr;
		av_dict_set(&opts, "protocol_whitelist", "file", 0);
		av_dict_set(&opts, "format_whitelist", "mov,mp4,m4a,3gp,3g2,mj2,matroska,webm,avi,mpeg,mpegts,flv", 0);
		const auto rc = avformat_open_input(&file, path.toUtf8().constData(), nullptr, &opts);
		av_dict_free(&opts);
		if (rc < 0 || !packet || avformat_find_stream_info(file, nullptr) < 0 ||
		    !video.decoder(file, AVMEDIA_TYPE_VIDEO)) {
			return false;
		}
		if (withAudio && !sound.decoder(file, AVMEDIA_TYPE_AUDIO)) {
			return false;
		}
		origin = file->start_time == AV_NOPTS_VALUE ? 0 : file->start_time;
		return true;
	}
	bool seek(int64_t pos)
	{
		const int64_t stamp = av_rescale_q(pos + origin, micros, video.source->time_base);
		if (av_seek_frame(file, video.index, stamp, AVSEEK_FLAG_BACKWARD) < 0) {
			return false;
		}
		avcodec_flush_buffers(video.input);
		if (sound.input) {
			avcodec_flush_buffers(sound.input);
		}
		return true;
	}
	QImage sample(int64_t at)
	{
		if (!seek(at)) {
			return {};
		}
		for (int i = 0; i < 1000 && av_read_frame(file, packet) >= 0; ++i) {
			if (packet->stream_index != video.index) {
				av_packet_unref(packet);
				continue;
			}
			int rc = avcodec_send_packet(video.input, packet);
			av_packet_unref(packet);
			if (rc < 0) {
				continue;
			}
			auto *frame = video.decoded.p;
			while (avcodec_receive_frame(video.input, frame) >= 0) {
				if (frame->best_effort_timestamp != AV_NOPTS_VALUE &&
				    av_rescale_q(frame->best_effort_timestamp, video.source->time_base, micros) -
						    origin + 50000 <
					    at) {
					continue;
				}
				if (frame->width < 1 || frame->height < 1) {
					return {};
				}
				const int w = 480, h = std::clamp(int(480. * frame->height / frame->width), 48, 860);
				QImage image(w, h, QImage::Format_RGBA8888);
				if (image.isNull()) {
					return {};
				}
				scale = sws_getCachedContext(scale, frame->width, frame->height,
							     AVPixelFormat(frame->format), w, h, AV_PIX_FMT_RGBA,
							     SWS_BILINEAR, nullptr, nullptr, nullptr);
				if (!scale) {
					return {};
				}
				uint8_t *pixels[] = {image.bits(), nullptr, nullptr, nullptr};
				int stride[] = {int(image.bytesPerLine()), 0, 0, 0};
				if (sws_scale(scale, frame->data, frame->linesize, 0, frame->height, pixels, stride) !=
				    h) {
					return {};
				}
				return image;
			}
		}
		return {};
	}
	bool configure(const QString &path)
	{
		if (avformat_alloc_output_context2(&out, nullptr, "mp4", path.toUtf8().constData()) < 0 || !out) {
			return false;
		}
		const auto *h264 = avcodec_find_encoder_by_name("libx264");
		if (!h264) {
			return false;
		}
		auto *v = video.enc = avcodec_alloc_context3(h264);
		if (!v || !output.p) {
			return false;
		}
		const int w = video.input->width, h = video.input->height;
		if (w < 2 || h < 2 || w > 16384 || h > 16384) {
			return false;
		}
		if (vertical) {
			v->width = 720;
			v->height = 1280;
		} else {
			double ratio = std::min({1., 1920. / w, 1080. / h});
			v->width = std::max(2, int(w * ratio) & ~1);
			v->height = std::max(2, int(h * ratio) & ~1);
		}
		auto fps = av_guess_frame_rate(file, video.source, nullptr);
		if (fps.den <= 0 || av_q2d(fps) < 1 || av_q2d(fps) > 120) {
			fps = {30, 1};
		}
		v->pix_fmt = AV_PIX_FMT_YUV420P;
		v->time_base = av_inv_q(fps);
		v->framerate = fps;
		v->gop_size = int(av_q2d(fps) * 2);
		v->max_b_frames = 0;
		v->thread_count = 3;
		av_opt_set(v->priv_data, "preset", "veryfast", 0);
		av_opt_set(v->priv_data, "crf", "19", 0);
		if (!video.encoder(out)) {
			return false;
		}
		video.sink->avg_frame_rate = fps;
		output.p->format = v->pix_fmt;
		output.p->width = v->width;
		output.p->height = v->height;
		if (av_frame_get_buffer(output.p, 32) < 0) {
			return false;
		}
		if (sound.input) {
			const auto *aac = avcodec_find_encoder(AV_CODEC_ID_AAC);
			if (!aac || !chunk.p || !converted.p) {
				return false;
			}
			auto *a = sound.enc = avcodec_alloc_context3(aac);
			if (!a) {
				return false;
			}
			a->sample_rate = 48000;
			a->sample_fmt = AV_SAMPLE_FMT_FLTP;
			a->bit_rate = 160000;
			a->time_base = {1, 48000};
			av_channel_layout_default(&a->ch_layout, 2);
			if (!sound.encoder(out) || a->frame_size < 1) {
				return false;
			}
			if (swr_alloc_set_opts2(&swr, &a->ch_layout, a->sample_fmt, a->sample_rate,
						&sound.input->ch_layout, sound.input->sample_fmt,
						sound.input->sample_rate, 0, nullptr) < 0 ||
			    swr_init(swr) < 0) {
				return false;
			}
			fifo = av_audio_fifo_alloc(a->sample_fmt, 2, 2 * a->frame_size);
			if (!fifo) {
				return false;
			}
			chunk.p->format = a->sample_fmt;
			chunk.p->sample_rate = a->sample_rate;
			chunk.p->nb_samples = a->frame_size;
			if (av_channel_layout_copy(&chunk.p->ch_layout, &a->ch_layout) < 0 ||
			    av_frame_get_buffer(chunk.p, 0) < 0) {
				return false;
			}
		}
		if (avio_open(&out->pb, path.toUtf8().constData(), AVIO_FLAG_WRITE) < 0) {
			return false;
		}
		AVDictionary *opts = nullptr;
		av_dict_set(&opts, "movflags", "+faststart", 0);
		const int status = avformat_write_header(out, &opts);
		av_dict_free(&opts);
		return status >= 0;
	}
	bool pixels(AVFrame *frame, int64_t at)
	{
		if (at < first) {
			return true;
		}
		auto *v = video.enc;
		int64_t pts = av_rescale_q(at - first, micros, v->time_base);
		if (pts <= video.lastPts) {
			return true;
		}
		if (av_frame_make_writable(output.p) < 0) {
			return false;
		}
		if (vertical) {
			int w = frame->width, h = frame->height;
			int cw = std::min(w, int(h * 9LL / 16)) & ~1, ch = std::min(h, int(w * 16LL / 9)) & ~1;
			if (cw < 2 || ch < 2) {
				return false;
			}
			frame->crop_left = std::clamp(w * focus / 100 - cw / 2, 0, w - cw) & ~1;
			frame->crop_right = w - cw - frame->crop_left;
			frame->crop_top = ((h - ch) / 2) & ~1;
			frame->crop_bottom = h - ch - frame->crop_top;
			if (av_frame_apply_cropping(frame, AV_FRAME_CROP_UNALIGNED) < 0) {
				return false;
			}
		}
		scale = sws_getCachedContext(scale, frame->width, frame->height, AVPixelFormat(frame->format), v->width,
					     v->height, v->pix_fmt, SWS_BICUBIC, nullptr, nullptr, nullptr);
		if (!scale || sws_scale(scale, frame->data, frame->linesize, 0, frame->height, output.p->data,
					output.p->linesize) != v->height) {
			return false;
		}
		output.p->pts = pts;
		output.p->duration = 1;
		video.lastPts = pts;
		++frames;
		return video.encode(out, output.p);
	}

	bool drain(bool finish)
	{
		const int frameSize = sound.enc->frame_size;
		while (av_audio_fifo_size(fifo) >= frameSize || (finish && av_audio_fifo_size(fifo) > 0)) {
			const int n = std::min(frameSize, av_audio_fifo_size(fifo));
			if (av_frame_make_writable(chunk.p) < 0) {
				return false;
			}
			chunk.p->nb_samples = n;
			chunk.p->pts = offset;
			if (av_audio_fifo_read(fifo, reinterpret_cast<void **>(chunk.p->data), n) != n ||
			    !sound.encode(out, chunk.p)) {
				return false;
			}
			offset += n;
		}
		return true;
	}
	bool copyAudio(AVFrame *frame, int64_t at)
	{
		int inputRate = sound.input->sample_rate;
		int n = frame->nb_samples;
		if (inputRate < 1 || n < 1) {
			return true;
		}
		if (at + av_rescale(n, 1000000, inputRate) <= first) {
			return true;
		}
		auto *a = sound.enc;
		int capacity = swr_get_out_samples(swr, n);
		if (capacity <= 0 || capacity > 480000) {
			return false;
		}
		auto *temp = converted.p;
		av_frame_unref(temp);
		temp->format = a->sample_fmt;
		temp->sample_rate = a->sample_rate;
		temp->nb_samples = capacity;
		if (av_channel_layout_copy(&temp->ch_layout, &a->ch_layout) < 0 || av_frame_get_buffer(temp, 0) < 0) {
			return false;
		}
		n = swr_convert(swr, temp->data, capacity, frame->extended_data, frame->nb_samples);
		if (n < 0) {
			return false;
		}
		const auto start = av_rescale(at - first, 48000, 1000000),
			   maxSamples = av_rescale(last - first, 48000, 1000000);
		if (offset == 0 && !av_audio_fifo_size(fifo)) {
			offset = std::max<int64_t>(0, start);
		}
		int skip = int(std::clamp<int64_t>(-start, 0, n));
		n = int(std::min<int64_t>(n - skip, maxSamples - offset - av_audio_fifo_size(fifo)));
		if (n <= 0) {
			return true;
		}
		void *planes[] = {temp->data[0] + skip * 4, temp->data[1] + skip * 4};
		return av_audio_fifo_write(fifo, planes, n) == n && drain(false);
	}
	bool pull(Track &track, AVPacket *p)
	{
		if (track.ended) {
			return true;
		}
		if (avcodec_send_packet(track.input, p) < 0) {
			return false;
		}
		auto *frame = track.decoded.p;
		int rc;
		while ((rc = avcodec_receive_frame(track.input, frame)) >= 0) {
			auto ts = frame->best_effort_timestamp;
			if (ts == AV_NOPTS_VALUE) {
				ts = frame->pts;
			}
			if (ts == AV_NOPTS_VALUE) {
				continue;
			}
			int64_t time = av_rescale_q(ts, track.source->time_base, micros) - origin;
			if (time >= last) {
				track.ended = true;
				return true;
			}
			if (&track == &video ? !pixels(frame, time) : !copyAudio(frame, time)) {
				return false;
			}
		}
		return rc == AVERROR(EAGAIN) || rc == AVERROR_EOF;
	}
	bool run(const QString &input, const QString &path, qint64 a, qint64 b, int x)
	{
		first = a * 1000;
		last = b * 1000;
		focus = x;
		vertical = x >= 0;
		if (!open(input) || (first && !seek(first)) || !configure(path)) {
			return false;
		}
		while (av_read_frame(file, packet) >= 0) {
			if (packet->stream_index == video.index && !pull(video, packet)) {
				return false;
			}
			if (packet->stream_index == sound.index && !pull(sound, packet)) {
				return false;
			}
			av_packet_unref(packet);
			if (video.ended && (!sound.input || sound.ended)) {
				break;
			}
		}
		if (!pull(video, nullptr) || !frames || !video.encode(out, nullptr)) {
			return false;
		}
		if (sound.input && (!pull(sound, nullptr) || !drain(true) || !sound.encode(out, nullptr))) {
			return false;
		}
		return av_write_trailer(out) >= 0 && avio_closep(&out->pb) >= 0;
	}
};
} // namespace

int encodeClip(const QString &in, const QString &out, qint64 a, qint64 b, int x)
{
	av_log_set_level(AV_LOG_ERROR);
	if (a < 0 || b <= a || b > 7LL * 86400000 || x < -1 || x > 100 || QFileInfo::exists(out) ||
	    QFileInfo(out).suffix().compare("mp4", Qt::CaseInsensitive)) {
		return 2;
	}
	const auto tmp = out + "." + QUuid::createUuid().toString(QUuid::Id128) + ".partial";
	if (!Transcode().run(in, tmp, a, b, x) || !QFile::rename(tmp, out)) {
		QFile::remove(tmp);
		return 1;
	}
	return 0;
}

int inspectClip(const QString &in, const QString &out, qint64 timeMs)
{
	av_log_set_level(AV_LOG_ERROR);
	Transcode job;
	if (!job.open(in, false)) {
		return 1;
	}
	const int64_t duration = job.file->duration > 0 ? job.file->duration : 0;
	if (timeMs < 0 || timeMs > 7LL * 86400000) {
		return 1;
	}
	auto image = job.sample(timeMs * 1000);
	if (image.isNull() || !image.save(out, "PNG")) {
		return 1;
	}
	auto at = detectSubject(image);
	QJsonObject reply{{"w", image.width()}, {"h", image.height()}, {"ms", qint64(duration / 1000)}, {"centro", at}};
	auto bytes = QJsonDocument(reply).toJson(QJsonDocument::Compact);
	fwrite(bytes.constData(), 1, size_t(bytes.size()), stdout);
	return 0;
}
