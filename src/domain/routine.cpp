#include "domain/routine.h"

#include "domain/catalog.h"

#include <QRandomGenerator>
#include <stdexcept>

namespace routine {
namespace {
void require(bool valid, const QString& message) {
    if (!valid)
        throw std::runtime_error(message.toStdString());
}
int newSeed(int original) {
    auto seed = original;
    while (seed == original)
        seed = QRandomGenerator::global()->bounded(1, 2000000001);
    return seed;
}
} // namespace

Obj configure(const Obj& source, const Obj& sample) {
    require(!source.contains("basis") && reached(source) >= 6 && planId(source) == methodHash(source),
            "请先批准原方案。");
    auto c = source.value("config").toObject();
    for (auto key : {"sample", "operator", "sampleMl", "n"})
        c[key] = sample.value(key);
    for (const auto& field : catalog::get(c.value("profile").toString()).inputs)
        c[field.key] = sample.value(field.key);
    const QString name = c.value("sample").toString().trimmed();
    require(!name.isEmpty() && !c.value("operator").toString().trimmed().isEmpty(),
            "请填写样品号和操作人。");
    c["name"] = source.value("config").toObject()["name"].toString() + " · " + name;
    c["seed"] = newSeed(c.value("seed").toInt());
    if (sample.contains("execution")) {
        const auto mode = sample.value("execution");
        require(source.value("design").toObject().value("executionOptions").toArray().contains(mode),
                "该版本未批准此执行模式。");
        c["prepMode"] = mode;
        c["titMode"] = mode;
        if (source.value("design").toObject().contains("autoVariant"))
            c["uvMode"] = mode;
    }
    c["routine"] = true;
    return c;
}

QStringList violations(const Obj& check) {
    QStringList result;
    for (auto v : check.value("constraints").toArray()) {
        auto r = v.toObject();
        if (!r.value("ok").toBool())
            result << asText(r.value("name")) + "    " + asText(r.value("detail"));
    }
    if (!check.value("ok").toBool() && result.isEmpty())
        result << "未取得适用性核查结果。";
    return result;
}

Arr batchProcedure(const Obj& frozen, const QString& sequence) {
    Arr steps = frozen.value("sop").toArray();
    int index = frozen.value("sequenceIndex").toInt(-1);
    // v0.2 plans stored the sequence as text only.
    if (index < 0) {
        for (int i = 0; i < steps.size(); ++i)
            if (steps.at(i).toString().startsWith("试验顺序　")) {
                index = i;
                break;
            }
    }
    require(index >= 0 && index < steps.size() && !sequence.isEmpty(),
            "未找到原方案的试验顺序，请重新设计。");
    steps[index] = sequence;
    return steps;
}

Obj executionDesign(const Obj& source, const Obj& config) {
    auto d = source.value("design").toObject(), locked = source.value("config").toObject();
    const auto mode = config.value("prepMode");
    if (d.value("executionOptions").toArray().contains(mode) && mode == config.value("titMode")) {
        locked["prepMode"] = mode;
        locked["titMode"] = mode;
        if (d.contains("autoVariant")) {
            locked["uvMode"] = mode;
            const auto variant = d.value(mode == "manual" ? "manualVariant" : "autoVariant").toObject();
            require(!variant.value("sop").toArray().isEmpty() && variant.value("manual").isArray(),
                    "批准的操作规程不完整。");
            for (auto key : {"sop", "sequenceIndex", "manual"})
                d[key] = variant.value(key);
        } else if (mode == "manual") {
            const auto variant = d.value("manualVariant").toObject();
            require(!variant.value("sop").toArray().isEmpty(), "缺少已批准的人工规程。");
            for (auto key : {"sop", "sequenceIndex"})
                d[key] = variant.value(key);
        }
    }
    require(fixedConditions(config) == fixedConditions(locked), "复用方法的锁定参数发生变化。");
    return d;
}

Obj create(const Obj& source, const Obj& c, const Obj& check) {
    const auto failures = violations(check);
    require(failures.isEmpty(), failures.join("\n"));
    auto design = executionDesign(source, c);
    for (auto key :
         {"constraints", "required", "volume", "rows", "avoided", "avoidedSampleMl", "sequence", "engine"})
        design[key] = check.value(key);
    design["sop"] = batchProcedure(design, check.value("sequence").toString());
    // Never carry old raw runs, approvals, calibrations, documents, sample photos,
    // LLM prompts, or instrument data into a new analytical batch.
    Obj next{{"id", uid()}, {"serial", 0}, {"time", stamp()}, {"version", 1},
             {"step", 3},   {"config", c}, {"design", design}};
    for (auto key : {"sources", "sopNote", "methodNote"})
        if (source.contains(key))
            next[key] = source.value(key);
    next["origin"] = provenance(next);
    const auto approved = source.value("approval").toObject();
    next["basis"] = Obj{{"hash", planId(source)},
                        {"project", source.value("id")},
                        {"version", source.value("version")},
                        {"name", source.value("config").toObject()["name"]},
                        {"approvedAt", approved.value("at")},
                        {"approvedBy", approved.value("operator")},
                        {"origin", approved.value("origin")},
                        {"scopeConfirmedAt", stamp()},
                        {"sourceEngine", source.value("design").toObject()["engine"]},
                        {"scopeHash", hashOf(Obj{{"config", c}, {"design", design}})}};
    logEvent(next, "确认同一基质及适用范围，沿用已批准方案 " + planId(source).left(12));
    return next;
}

Obj authorize(const Obj& current) {
    require(current.contains("basis") && current.value("prep").toObject()["ok"].toBool() &&
                !current.value("prep").toObject()["ticket"].toString().isEmpty(),
            "本批尚未完成配液和标定核查。");
    if (current.contains("approval")) {
        require(current.value("approval").toObject()["hash"].toString() == methodHash(current),
                "批次与原记录不符。");
        return current;
    }
    auto next = current;
    next["approval"] = Obj{{"hash", methodHash(current)},
                           {"at", stamp()},
                           {"operator", current.value("config").toObject()["operator"]},
                           {"origin", provenance(current)},
                           {"type", "routine"},
                           {"plan", planId(current)}};
    logEvent(next, "依据原批准版本和本批核查绑定执行参数");
    return next;
}

Obj derive(const Obj& source) {
    Obj copy = freshProject();
    auto c = source.value("config").toObject();
    c.remove("routine");
    c["seed"] = newSeed(c.value("seed").toInt());
    c["name"] = c.value("name").toString() + " · 修订";
    c["sample"] = "S-" + copy.value("id").toString().left(6).toUpper();
    copy["config"] = c;
    copy.remove("events");
    copy["derivedFrom"] = planId(source);
    for (auto k : {"sources", "methodNote"})
        if (source.contains(k))
            copy[k] = source.value(k);
    logEvent(copy, "复制方法条件，重新开展设计与验证 · " + planId(source).left(12));
    return copy;
}

QStringList procedure(const Obj& record) {
    const auto d = record.value("design").toObject();
    QStringList steps;
    for (auto entry : d.value("sop").toArray()) {
        auto instruction = entry.toString();
        if (record.contains("basis") && instruction.startsWith("试验顺序　"))
            instruction = d.value("sequence").toString();
        steps << instruction;
    }
    return steps;
}
} // namespace routine
