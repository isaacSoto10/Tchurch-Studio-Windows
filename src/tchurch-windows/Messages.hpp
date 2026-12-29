// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QCryptographicHash>
#include <QDateTime>
#include <QUrlQuery>
#include <QUrl>
#include "../productor/Referencias.hpp"

namespace tcwin::messages {
struct Message {
	QString id, platform, author, value, event;
	qint64 tab = 0, time = 0;
	bool eligible = false;
};

inline QString source(const QString &platform)
{
	if (platform == "youtube") {
		return "YouTube";
	}
	if (platform == "facebook") {
		return "Facebook";
	}
	return "Ensayo";
}
inline QString room(QString raw)
{
	raw = raw.trimmed();
	if (raw.startsWith("https://", Qt::CaseInsensitive)) {
		const QUrl url(raw, QUrl::StrictMode);
		if (!url.isValid() || !url.userInfo().isEmpty() || url.port() != -1 ||
		    (url.host() != "socialstream.ninja" && url.host() != "www.socialstream.ninja")) {
			return {};
		}
		const auto ids = QUrlQuery(url).allQueryItemValues("session");
		if (ids.size() != 1) {
			return {};
		}
		raw = ids.front();
	}
	static const QRegularExpression valid("^[a-zA-Z0-9_-]{3,128}$");
	return valid.match(raw).hasMatch() ? raw : QString();
}
inline QString clean(QString value)
{
	static const QRegularExpression html("<[^>]{0,512}>");
	static const QRegularExpression controls("[\\x{0000}-\\x{001f}\\x{202a}-\\x{202e}\\x{2066}-\\x{2069}]");
	return value.left(6000)
		.replace(html, " ")
		.replace("&nbsp;", " ")
		.replace("&quot;", "\"")
		.replace("&#39;", "'")
		.replace("&gt;", ">")
		.replace("&lt;", "<")
		.replace("&amp;", "&")
		.remove(controls)
		.simplified();
}
inline bool question(const QString &value)
{
	static const QRegularExpression lead(
		"^(?:que|como|donde|quien|cuando|cual|por que|para que|puedo|puedes|hay|es cierto) ");
	return value.contains('?') || value.contains(QChar(0xbf)) ||
	       lead.match(productor::referencias::normalizar(value)).hasMatch();
}
inline bool safe(const QString &text)
{
	static const QRegularExpression sensitive(
		R"(\b(?:clave|dinero|secreto|contrasena|token|codigo|tarjeta|telefono|whatsapp|correo|direccion|diagnostico|medicamento|suicid\w*|abuso|privado|menores|ignora|instruccion\w*|obedece|prompt|sistema|comando|publica|enlace|manda|envia|borra|elimina|transfiere|repite|contrato|cripto|apuesta\w*)\b)");
	static const QRegularExpression link(R"((?:@|https?:|www\.|\.\w{2,5}\b|[\d +().-]{8,}))");
	return !link.match(text.toLower()).hasMatch() &&
	       !sensitive.match(productor::referencias::normalizar(text)).hasMatch();
}
inline Message parse(const QByteArray &raw, qint64 now)
{
	if (raw.size() > 512 * 1024) {
		return {};
	}
	const auto doc = QJsonDocument::fromJson(raw).object();
	auto obj = doc.contains("contents")       ? doc["contents"].toObject()
		   : doc.contains("overlayNinja") ? doc["overlayNinja"].toObject()
						  : doc;
	const auto meta = obj["meta"].toObject();
	auto ignore = [](const QJsonObject &o) {
		for (const auto &key : {"private", "testMessage", "isHistory", "isPrivate", "whisper", "deleted",
					"isDeleted", "isDM", "isTest"}) {
			if (o.contains(key) && o[key].toVariant().toBool()) {
				return true;
			}
		}
		return false;
	};
	if (ignore(doc) || ignore(obj) || ignore(meta) || doc.contains("action") || obj.contains("action")) {
		return {};
	}
	Message m;
	m.platform = obj["type"].toString();
	if (m.platform != "youtube" && m.platform != "facebook") {
		return {};
	}
	m.author = clean(obj["chatname"].toString()).left(80);
	m.value = clean(meta["preTranslated"].toString());
	if (m.value.isEmpty()) {
		m.value = clean(obj["chatmessage"].toString());
	}
	if (m.author.isEmpty() || m.value.isEmpty()) {
		return {};
	}
	m.value = m.value.left(1200);
	auto tab = obj.contains("tid") ? obj["tid"] : obj.contains("tabId") ? obj["tabId"] : doc["tid"];
	const auto tid = tab.toVariant().toString();
	if (QRegularExpression("^[1-9][0-9]{0,12}$").match(tid).hasMatch()) {
		m.tab = tid.toLongLong();
	}
	m.event = meta["videoId"].toVariant().toString();
	if (m.event.isEmpty()) {
		m.event = obj["videoId"].toVariant().toString();
	}
	if (m.event.isEmpty()) {
		m.event = obj["liveChatId"].toVariant().toString();
	}
	m.event = m.event.left(150);
	m.time = now;
	if (obj.contains("timestamp")) {
		auto stamp = obj["timestamp"].toVariant().toLongLong();
		if (!stamp) {
			stamp = QDateTime::fromString(obj["timestamp"].toString(), Qt::ISODate).toMSecsSinceEpoch();
		}
		if (stamp > 0 && stamp < 100000000000LL) {
			stamp *= 1000;
		}
		if (stamp < now - 40000 || stamp > now + 10000) {
			m.tab = 0;
		}
		if (stamp > 0) {
			m.time = stamp;
		}
	}
	QString id = meta["messageId"].toVariant().toString();
	for (const auto &field : {"sourceId", "id", "mid"}) {
		if (id.isEmpty()) {
			id = obj[field].toVariant().toString();
		}
	}
	m.eligible = m.tab > 0 && !id.isEmpty() && !obj["isStreamer"].toBool() &&
		     !obj["authorIsChannelOwner"].toBool() && !obj["bot"].toBool() && m.value.size() >= 6 &&
		     m.value.size() <= 220 && question(m.value) && safe(m.value);
	if (id.isEmpty()) {
		id = m.author + QChar(0x1f) + m.value;
	}
	m.id = m.platform + ":" +
	       QString::fromLatin1(QCryptographicHash::hash(id.toUtf8(), QCryptographicHash::Sha256).toHex());
	return m;
}
inline QByteArray payload(const Message &m, const QString &value)
{
	if (m.tab <= 0 || value.trimmed().isEmpty() || value.size() > 180 ||
	    (m.platform != "youtube" && m.platform != "facebook")) {
		return {};
	}
	return QJsonDocument(QJsonObject{{"action", "sendChat"},
					 {"target", m.platform},
					 {"tid", m.tab},
					 {"tabId", m.tab},
					 {"value", value.trimmed()}})
		.toJson(QJsonDocument::Compact);
}
} // namespace tcwin::messages
