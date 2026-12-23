#pragma once
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

// Chat Completions SSE. Buffer bytes until a complete line, including split UTF-8.
class ChatStream {
    QByteArray pending;
    qsizetype offset = 0;
    bool stopped = false;

    void event(QByteArray data) {
        seen = true;
        if (data.isEmpty() || done || !failure.isEmpty())
            return;
        if (data == "[DONE]") {
            done = true;
            return;
        }
        const auto doc = QJsonDocument::fromJson(data);
        const auto root = doc.object();
        if (!doc.isObject() || root["error"].isObject() || root["type"] == "error") {
            failure = "模型流返回错误或无效数据，未采用片段。";
            return;
        }
        const auto choices = root["choices"].toArray();
        if (choices.isEmpty())
            return; // Usage-only and keepalive events.
        auto first = choices.first().toObject();
        auto delta = first["delta"].toObject();
        if (delta.isEmpty())
            delta = first["message"].toObject();
        text += delta["content"].toString();
        reasoning += delta["reasoning_content"].toString().size() + delta["reasoning"].toString().size();
        const auto reason = first["finish_reason"].toString();
        if (reason == "stop")
            stopped = true;
        else if (!reason.isEmpty())
            failure = reason == "length" ? "模型达到输出上限，回复被截断。" : "模型未正常完成，未采用片段。";
    }

public:
    bool seen = false, done = false;
    QString text, failure;
    qsizetype reasoning = 0;

    void feed(const QByteArray& chunk) {
        pending += chunk;
        qsizetype start = 0, pos;
        while ((pos = pending.indexOf('\n', offset)) >= 0) {
            const auto line = pending.mid(start, pos - start).trimmed();
            start = offset = pos + 1;
            if (line.startsWith("data:"))
                event(line.mid(5).trimmed());
            else if (line == "event: error")
                failure = "上游返回错误事件，未采用片段。";
        }
        pending.remove(0, start);
        offset = pending.size();
    }

    QString problem() const {
        if (!failure.isEmpty())
            return failure;
        if (!done && !stopped)
            return "模型流提前中断，未收到完成标记，未采用片段。";
        if (text.trimmed().isEmpty())
            return "未收到模型正文。请核对接口兼容性或降低推理强度。";
        return {};
    }
};
