// SPDX-License-Identifier: GPL-2.0-or-later
// Stream copy from the closest preceding keyframe. Each original track is retained.
#include <QString>
#include <QFile>
#include <QFileInfo>
#include <vector>
#include <algorithm>
#include <memory>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
}

namespace {
struct Writer {
	AVFormatContext *source = nullptr, *dest = nullptr;
	AVPacket *packet = av_packet_alloc();
	~Writer()
	{
		av_packet_free(&packet);
		avformat_close_input(&source);
		if (dest) {
			if (dest->pb) {
				avio_closep(&dest->pb);
			}
			avformat_free_context(dest);
		}
	}

	bool copy(const QString &in, const QString &out, qint64 first, qint64 last)
	{
		if (first < 0 || last <= first || last > 7LL * 86400000 || !packet) {
			return false;
		}
		AVDictionary *opt = nullptr;
		av_dict_set(&opt, "protocol_whitelist", "file", 0);
		av_dict_set(&opt, "format_whitelist", "mov,mp4,m4a,3gp,3g2,mj2,matroska,webm,avi,mpeg,mpegts,flv", 0);
		const int code = avformat_open_input(&source, in.toUtf8().constData(), nullptr, &opt);
		av_dict_free(&opt);
		if (code < 0 || avformat_find_stream_info(source, nullptr) < 0) {
			return false;
		}
		const auto video = av_find_best_stream(source, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
		if (video < 0) {
			return false;
		}
		const auto name = out.toUtf8();
		if (avformat_alloc_output_context2(&dest, nullptr, "matroska", name.constData()) < 0 || !dest) {
			return false;
		}
		std::vector<int> ids(source->nb_streams, -1);
		for (unsigned i = 0; i < source->nb_streams; i++) {
			const auto *input = source->streams[i];
			if (i != unsigned(video) && input->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) {
				continue;
			}
			auto *output = avformat_new_stream(dest, nullptr);
			if (!output || avcodec_parameters_copy(output->codecpar, input->codecpar) < 0) {
				return false;
			}
			output->codecpar->codec_tag = 0;
			output->time_base = input->time_base;
			ids[i] = output->index;
		}
		const int64_t origin = source->start_time == AV_NOPTS_VALUE ? 0 : source->start_time;
		const AVRational us{1, 1000000};
		auto vt = source->streams[video]->time_base;
		auto target = av_rescale_q(first * 1000 + origin, us, vt);
		if (first && av_seek_frame(source, video, target, AVSEEK_FLAG_BACKWARD) < 0) {
			return false;
		}
		if (avio_open(&dest->pb, name.constData(), AVIO_FLAG_WRITE) < 0 ||
		    avformat_write_header(dest, nullptr) < 0) {
			return false;
		}
		int64_t offset = AV_NOPTS_VALUE;
		int frames = 0;
		while (av_read_frame(source, packet) >= 0) {
			const int id = packet->stream_index;
			if (id < 0 || size_t(id) >= ids.size() || ids[id] < 0) {
				av_packet_unref(packet);
				continue;
			}
			const auto tb = source->streams[id]->time_base;
			const auto tick = packet->dts == AV_NOPTS_VALUE ? packet->pts : packet->dts;
			if (tick == AV_NOPTS_VALUE) {
				av_packet_unref(packet);
				continue;
			}
			const int64_t time = av_rescale_q(tick, tb, us);
			if (time >= last * 1000 + origin) {
				if (id == video) {
					break;
				}
				av_packet_unref(packet);
				continue;
			}
			if (offset == AV_NOPTS_VALUE && id == video && (packet->flags & AV_PKT_FLAG_KEY)) {
				offset = time;
			}
			if (offset == AV_NOPTS_VALUE || time < offset) {
				av_packet_unref(packet);
				continue;
			}
			const auto start = av_rescale_q(offset, us, tb);
			if (packet->pts != AV_NOPTS_VALUE) {
				packet->pts -= start;
			}
			if (packet->dts != AV_NOPTS_VALUE) {
				packet->dts -= start;
			}
			packet->stream_index = ids[id];
			packet->pos = -1;
			av_packet_rescale_ts(packet, tb, dest->streams[ids[id]]->time_base);
			if (av_interleaved_write_frame(dest, packet) < 0) {
				return false;
			}
			if (id == video) {
				++frames;
			}
		}
		return frames > 0 && av_write_trailer(dest) >= 0 && avio_closep(&dest->pb) >= 0;
	}
};
} // namespace
int makeClip(const QString &in, const QString &out, qint64 first, qint64 last)
{
	if (QFileInfo(out).suffix().compare("mkv", Qt::CaseInsensitive)) {
		return 2;
	}
	const auto temp = out + ".partial";
	if (QFileInfo::exists(temp) || QFileInfo::exists(out)) {
		return 2;
	}
	if (!Writer().copy(in, temp, first, last) || !QFile::rename(temp, out)) {
		QFile::remove(temp);
		return 1;
	}
	return 0;
}
