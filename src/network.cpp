#include "workspace.h"
#include "activity.h"
#include "chatstream.h"
#include <QElapsedTimer>

#include <QDate>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QTabWidget>
#include <QTimer>
#include <QUrlQuery>
#include <QUuid>
#include <stdexcept>

using namespace ui;
namespace {
QString doiOf(QString value) {
    value = value.trimmed().toLower();
    value.remove(QRegularExpression("^https?://(dx\\.)?doi\\.org/"));
    value.remove(QRegularExpression("^doi:\\s*"));
    return QRegularExpression("^10\\.[0-9]{4,9}/[^\\s<>]+$").match(value).hasMatch() ? value : "";
}
bool safeAddress(const QUrl& u) {
    const QString host = u.host().toLower();
    bool local = (host == "localhost" || host == "127.0.0.1" || host == "::1");
    return u.isValid() && !host.isEmpty() && u.userInfo().isEmpty() && u.fragment().isEmpty() &&
           (u.scheme() == "https" || (u.scheme() == "http" && local));
}
QUrl chatUrl(QString root) {
    QUrl base(root.trimmed(), QUrl::StrictMode);
    if (!safeAddress(base) || base.hasQuery())
        throw std::runtime_error("接口地址须使用 HTTPS 或本机 HTTP，不能含密码、查询串或片段。");
    auto path = base.path();
    while (path.endsWith('/'))
        path.chop(1);
    if (!path.endsWith("/chat/completions"))
        path += "/chat/completions";
    base.setPath(path);
    return base;
}
Arr paperRecords(const Obj& doc, bool cross, const QString& term) {
    auto items =
        cross ? doc.value("message").toObject()["items"].toArray() : doc.value("results").toArray();
    Arr results;
    for (auto v : items) {
        Obj r = v.toObject();
        auto title =
            cross ? r.value("title").toArray().at(0).toString() : r.value("display_name").toString();
        auto doi = doiOf(r[cross ? "DOI" : "doi"].toString());
        auto year = cross ? r.value("issued").toObject()["date-parts"].toArray().at(0).toArray().at(0)
                          : r.value("publication_year");
        auto url = doi.isEmpty() ? r[cross ? "URL" : "id"].toString() : "https://doi.org/" + doi;
        if (title.isEmpty() || !safeAddress(QUrl(url)))
            continue;
        results.append(Obj{{"title", title.left(800)},
                           {"doi", doi},
                           {"year", asText(year)},
                           {"url", url},
                           {"level", "联网题录 · 未核实全文"},
                           {"kind", cross ? "Crossref" : "OpenAlex"},
                           {"query", term},
                           {"retrieved", stamp()}});
        if (results.size() >= 12)
            break;
    }

    return results;
}
} // namespace
void Workspace::sendWeb(QNetworkRequest req, QByteArray post, std::function<void(Obj)> done,
                        std::function<void(QString)> fallback, bool designRequest) {
    if (activeReply || lab.busy() || running)
        return;
    if (!safeAddress(req.url()))
        throw std::runtime_error("来源网址不可用。");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    req.setRawHeader("User-Agent", "ChemPilot/" CP_VERSION " (analytical research desktop)");
    req.setRawHeader("Accept", post.isEmpty() ? "application/json" : "text/event-stream, application/json");
    if (!post.isEmpty()) {
        req.setRawHeader("Connection", "keep-alive");
        req.setRawHeader("Cache-Control", "no-cache");
    }
    req.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    req.setTransferTimeout(post.isEmpty() ? 22000 : 0);
    bool enable = nextButton->isEnabled();
    busy(true);
    webActivity(!post.isEmpty(), designRequest);
    tip("正在等待所选服务响应…");
    auto r = post.isEmpty() ? web.get(req) : web.post(req, post);
    activeReply = r;
    const bool modelRequest = !post.isEmpty();
    r->setProperty("modelRequest", modelRequest);
    auto bytes = std::make_shared<QByteArray>();
    auto stream = std::make_shared<ChatStream>();
    QElapsedTimer elapsed;
    elapsed.start();
    auto idle = new QTimer(r);
    idle->setSingleShot(true);
    auto pulse = new QTimer(r);
    if (modelRequest) {
        auto timeout = [r] {
            if (!r->isFinished()) {
                r->setProperty("idleTimeout", true);
                r->abort();
            }
        };
        connect(idle, &QTimer::timeout, r, timeout);
        idle->start(600000);
        // Keepalives alone must not extend a stuck request indefinitely.
        QTimer::singleShot(1800000, r, timeout);
        connect(pulse, &QTimer::timeout, this, [this, r, elapsed, bytes, stream] {
            if (activeReply != r)
                return;
            QString status;
            if (r->property("confirmStop").toBool())
                status = "再次点击确认断开，可能仍计费。继续等待无需操作。";
            else if (!stream->text.isEmpty())
                status = QString("生成中 · 已收到 %1 字").arg(stream->text.size());
            else if (stream->reasoning)
                status = QString("模型推理中 · 已收到 %1 字").arg(stream->reasoning);
            else if (!bytes->isEmpty() || r->attribute(QNetworkRequest::HttpStatusCodeAttribute).isValid())
                status = "服务已响应 · 等待模型正文，未重发";
            else
                status = "等待服务首包 · 慢模型可能需要数分钟，未重发";
            activity->updateDetail(QString("%1 · %2 秒 · %3").arg(model).arg(elapsed.elapsed() / 1000).arg(status));
        });
        pulse->start(1000);
    }
    auto consume = [r, bytes, stream, idle, modelRequest] {
        const auto chunk = r->readAll();
        if (chunk.isEmpty())
            return;
        if (bytes->size() + chunk.size() > 8000000) {
            r->setProperty("oversize", true);
            if (!r->isFinished())
                r->abort();
            return;
        }
        bytes->append(chunk);
        if (modelRequest) {
            idle->start(600000);
            stream->feed(chunk);
        }
    };
    connect(r, &QNetworkReply::readyRead, r, consume);
    connect(r, &QNetworkReply::finished, this,
            [this, r, req, post, bytes, stream, consume, idle, pulse, elapsed, done, enable, fallback, designRequest] {
        if (r->isOpen())
            consume();
        idle->stop();
        pulse->stop();
        r->deleteLater();
        activeReply = nullptr;
        busy(false);
        nextButton->setEnabled(enable);
        auto code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        auto failed = [&](QString why, bool cancelled = false) {
            if (!post.isEmpty())
                why += QString("（%1 秒，收到 %2 字节，正文 %3 字）")
                           .arg(elapsed.elapsed() / 1000).arg(bytes->size()).arg(stream->text.size());
            guard([&] {
                if (fallback && !cancelled)
                    fallback(why);
                else
                    webProblem(why, designRequest, cancelled);
            });
        };
        if (r->property("oversize").toBool())
            return failed("响应过大，已停止读取。可缩小本次任务范围。");
        if (r->property("idleTimeout").toBool())
            return failed("等待超时（连续 10 分钟无数据或总计 30 分钟）。未自动重发。");
        if (r->property("userStop").toBool())
            return failed("已确认取消本次请求。", true);
        if (r->error() == QNetworkReply::TimeoutError)
            return failed("网络连接超时，请检查代理或服务状态。");
        if (!post.isEmpty())
            stream->feed("\n");
        if (code == 301 || code == 302 || code == 307 || code == 308) {
            auto loc = r->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
            if (!loc.isValid())
                loc = QUrl::fromEncoded(r->rawHeader("Location").trimmed());
            const auto target = req.url().resolved(loc);
            const int depth = req.attribute(QNetworkRequest::User).toInt();
            const auto origin = [](const QUrl& url) {
                return url.adjusted(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment);
            };
            if (origin(target) != origin(req.url()))
                return failed("已阻止跨站重定向。请直接填写最终接口地址，避免泄露凭据。");
            if (target.isValid() && safeAddress(target) && depth < 5) {
                QNetworkRequest nextReq = req;
                nextReq.setUrl(target);
                nextReq.setAttribute(QNetworkRequest::User, depth + 1);
                sendWeb(nextReq, post, done, fallback, designRequest);
                return;
            }
            return failed(QString("HTTP %1 · 重定向地址无效或跳转次数过多。").arg(code));
        }
        if (code < 200 || code > 299 || r->error() != QNetworkReply::NoError) {
            // A missing HTTP status does not mean the upstream never accepted a paid POST.
            if (!code || (code >= 200 && code <= 299)) {
                if (r->error() == QNetworkReply::SslHandshakeFailedError)
                    return failed("TLS 握手失败，请核对证书、系统时间和代理。");
                if (r->error() == QNetworkReply::HostNotFoundError)
                    return failed("无法解析服务域名，请检查地址和 DNS。");
                return failed(QString("连接中断（Qt %1），请检查中转或代理。未自动重发。").arg(int(r->error())));
            }
            QString reason = code == 401 || code == 403  ? "请在设置中检查密钥与访问权限。"
                             : code == 402               ? "服务额度不足，请检查账户余额。"
                             : code == 429               ? "请求频率或额度受限，请稍后重试。"
                             : code >= 500               ? "服务暂时不可用，请稍后重试。"
                             : code >= 300 && code < 400 ? "为保护密钥，未自动跳转，请检查服务地址。"
                                                         : "请检查服务地址、请求格式和模型名称。";
            return failed(QString("HTTP %1 · ").arg(code) + reason);
        }
        if (!post.isEmpty() && (stream->seen || !stream->failure.isEmpty() ||
            r->rawHeader("Content-Type").toLower().startsWith("text/event-stream"))) {
            const QString issue = stream->problem();
            if (!issue.isEmpty())
                return failed(issue);
            Obj synthesized{
                {"choices", Arr{Obj{{"message", Obj{{"role", "assistant"}, {"content", stream->text}}}}}}};
            guard([&] { done(synthesized); });
            return;
        }
        auto doc = QJsonDocument::fromJson(*bytes);
        if (!doc.isObject())
            return failed("服务未返回有效 JSON，请核对接口地址和服务状态。");
        if (!post.isEmpty()) {
            const auto finish = doc.object()["choices"].toArray().at(0).toObject()["finish_reason"].toString();
            if (doc.object()["error"].isObject() || (!finish.isEmpty() && finish != "stop"))
                return failed("服务返回错误或模型输出被截断，未采用回复。");
        }
        guard([&] { done(doc.object()); });
    });
}
void Workspace::lookup(QString local) {
    if (query.trimmed().isEmpty()) {
        tip("请填写检索词。", true);
        return;
    }
    bool cross = engine == "Crossref";
    QUrl url(!local.isEmpty() ? local
             : cross          ? "https://api.crossref.org/works"
                              : "https://api.openalex.org/works");
    QUrlQuery args;
    args.addQueryItem(cross ? "query.bibliographic" : "search", query.trimmed());
    args.addQueryItem(cross ? "rows" : "per-page", "10");
    if (!cross && !openAlexKey.isEmpty())
        args.addQueryItem("api_key", openAlexKey);
    url.setQuery(args);
    auto term = query.trimmed();
    sendWeb(QNetworkRequest(url), {}, [this, cross, term](Obj doc) {
        results = paperRecords(doc, cross, term);
        message = QString("返回 %1 条题录。请核对出版页与实际适用范围。").arg(results.size());
        render(10);
    });
}
void Workspace::findDesignPapers(const QString& term) {
    auto finish = [this, term](QString note, Arr papers = {}) {
        startDesign(true, Obj{{"service", "Crossref"},
                              {"query", term},
                              {"at", stamp()},
                              {"items", papers},
                              {"note", note}});
    };
    if (term.isEmpty()) {
        finish("未提取到检索词，本轮直接设计。");
        return;
    }
    QUrl url(testing && !testSearchUrl.isEmpty() ? testSearchUrl : "https://api.crossref.org/works");
    QUrlQuery args;
    args.addQueryItem("query.bibliographic", term);
    args.addQueryItem("rows", "12");
    args.addQueryItem("select", "DOI,title,issued");
    url.setQuery(args);
    sendWeb(
        QNetworkRequest(url), {},
        [this, term, finish](Obj doc) {
            Arr papers;
            QSet<QString> seen;
            auto found = paperRecords(doc, true, term);
            // Within Crossref's top matches, prefer recent titles. These are leads, not verified evidence.
            for (int pass = 0; pass < 2 && papers.size() < 4; ++pass) {
                for (auto item : found) {
                    auto paper = item.toObject();
                    auto doi = paper["doi"].toString();
                    int year = paper["year"].toString().toInt();
                    if (doi.isEmpty() || seen.contains(doi) || year > QDate::currentDate().year() ||
                        (pass == 0 && year < QDate::currentDate().year() - 4))
                        continue;
                    seen.insert(doi);
                    auto id = db.addPaper(paper);
                    paper["id"] = id;
                    papers.append(paper);
                    if (papers.size() == 4)
                        break;
                }
            }
            finish(papers.isEmpty()
                       ? QString("未找到可核对 DOI 的题录，本轮直接设计。")
                       : QString("Crossref 检索到 %1 条题录，已按 DOI 保存。未核全文，仅作线索。")
                             .arg(papers.size()),
                   papers);
        },
        [finish](QString why) { finish(why + "，已转为直接设计。"); });
    tip("正在按检索词查找论文，随后自动设计…");
}
void Workspace::linkPaper(Obj paper) {
    auto id = paper.value("id").toString();
    if (id.isEmpty())
        id = db.addPaper(paper);
    if (p.contains("approval") || p.contains("basis")) {
        tip("已保存在本地文献库，已批准的批次不会追加引用。");
        return;
    }
    auto ids = p.value("sources").toArray();
    if (!ids.contains(id)) {
        ids.append(id);
        remember("sources", ids, "加入研究来源 " + id);
    }
    message = "已关联到当前项目   ·   " + id;
    render(10);
}
void Workspace::sourcePage() {
    // ── Level 1: Unified Local SQLite Vector DB Overview & Hybrid Semantic Search ──
    auto vCard = card(body, "本地 SQLite 向量知识库 · 统一语义检索",
                      "三大分区物理隔离存储于 " + vectorStorePath() +
                          "：每次新设计自动按「用户标准库（优先）→ 闭环迭代经验库 → 在线文献库」顺序召回参考。");
    vCard->addWidget(
        row({badge(QStringLiteral("库一·在线文献 (%1)").arg(db.papers().size()), "neutral"),
             badge(QStringLiteral("库二·用户标准 (%1·优先)").arg(userStandards.size()), "good"),
             badge("库三·迭代经验", "warning"), nullptr},
            6));
    auto vQuery = line(vectorQueryText, "输入语义检索词，例如：高盐体系 钙离子 EDTA 掩蔽 干扰");
    vQuery->setObjectName("vectorQuery");
    connect(vQuery, &QLineEdit::textChanged, vQuery, [this](const QString& s) { vectorQueryText = s; });
    auto vScope = select({"全部三库", "仅库二：用户标准（优先）", "仅库一：在线文献", "仅库三：迭代经验"},
                         vectorScopeIndex);
    vScope->setObjectName("vectorScope");
    vScope->setMaximumWidth(175);
    connect(vScope, &QComboBox::currentIndexChanged, vScope, [this](int idx) { vectorScopeIndex = idx; });
    auto vBtn = button(
        "语义检索",
        [this, vQuery, vScope] {
            static const QStringList scopeKeys{"all", "user_standards", "online_literature", "iteration_lessons"};
            const QString q = vQuery->text().trimmed();
            if (q.isEmpty()) {
                tip("请先输入语义检索词。", true);
                return;
            }
            request("vector_search",
                    {{"query", q},
                     {"collection", scopeKeys.value(vScope->currentIndex(), "all")},
                     {"topK", 6},
                     {"storePath", vectorStorePath()}},
                    [this](Obj out) {
                        vectorHits = out.value("hits").toArray();
                        message = QString("语义检索返回 %1 条相关结果（向量库索引总量 %2）。")
                                      .arg(vectorHits.size())
                                      .arg(out.value("totalIndexed").toInt());
                        render(10);
                    });
        },
        "primary", "search");
    vBtn->setObjectName("vectorSearchBtn");
    connect(vQuery, &QLineEdit::returnPressed, vBtn, &QPushButton::click);
    vCard->addWidget(row({vQuery, vScope, vBtn}, 8));
    if (!vectorHits.isEmpty()) {
        for (const auto& item : vectorHits) {
            const auto h = item.toObject();
            const QString col = h.value("collection").toString();
            const QString colStyle = col == "user_standards"      ? "good"
                                     : col == "iteration_lessons" ? "warning"
                                                                  : "neutral";
            auto hitBox = new QFrame;
            hitBox->setObjectName("stepsStrip");
            auto hl = column(hitBox, 10, 4);
            hl->addWidget(row({badge(h.value("collectionZh").toString(col), colStyle),
                               badge("相似度 " + showNumber(h.value("score"), 3), "neutral"),
                               label(h.value("title").toString(), "field"), nullptr},
                              8));
            if (!h.value("note").toString().isEmpty())
                hl->addWidget(label("备注：" + h.value("note").toString(), "status"));
            hl->addWidget(label(h.value("snippet").toString(), "muted"));
            vCard->addWidget(hitBox);
        }
    }

    // ── Level 2: Clean Tiered Tabs separating Online Literature vs User Standards vs Iteration Memory ──
    auto tabs = new QTabWidget;
    tabs->setObjectName("sourceTabs");
    tabs->setUsesScrollButtons(true);
    tabs->setStyleSheet(
        "QTabWidget::pane { border:1px solid #e2e8f0; border-radius:12px; background:#ffffff; margin-top:-1px; } "
        "QTabBar::tab { background:#f1f5f9; color:#475569; padding:8px 12px; border-top-left-radius:9px; "
        "border-top-right-radius:9px; margin-right:4px; font-weight:600; font-size:13px; } "
        "QTabBar::tab:selected { background:#ffffff; color:#0f766e; border:1px solid #e2e8f0; border-bottom-color:#ffffff; }");

    // ── Tab 1: 库一 · 在线检索文献库（PDF 与索引） ──
    auto tabOnline = new QWidget;
    auto onlineL = column(tabOnline, 16, 12);
    onlineL->addWidget(label("1.1 在线题录检索（Crossref / OpenAlex）", "heading"));
    onlineL->addWidget(label("主动查询时仅发送检索词和所需凭据，题录可一键关联至当前分析项目。", "muted"));
    auto service = select({"Crossref", "OpenAlex"}, engine == "OpenAlex" ? 1 : 0);
    service->setMaximumWidth(154);
    auto term = line(query, "例如  automatic potentiometric titration");
    term->setMaxLength(360);
    auto key = line(openAlexKey, "OpenAlex API key（按服务要求填写，本次会话有效）");
    key->setEchoMode(QLineEdit::Password);
    key->setVisible(engine == "OpenAlex");
    connect(key, &QLineEdit::textChanged, key, [this](QString value) { openAlexKey = value.trimmed(); });
    connect(service, &QComboBox::currentTextChanged, service, [this, key](QString text) {
        engine = text;
        key->setVisible(text == "OpenAlex");
    });
    connect(term, &QLineEdit::textChanged, term, [this](QString value) { query = value; });
    auto find = button("查找文献", [this] { lookup(); }, "primary", "search");
    connect(term, &QLineEdit::returnPressed, find, &QPushButton::click);
    onlineL->addWidget(row({service, term, find}));
    onlineL->addWidget(key);

    auto buildList = [this](QVBoxLayout* parent, QVector<Obj> entries, bool local) {
        auto t = table({"来源", "年份", "题名", "阅读程度"}, entries.size(), local ? 6 : 4);
        t->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        t->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        t->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
        int i = 0;
        for (auto r : entries)
            populate(t, i++,
                     {local ? r.value("id").toString() : asText(r.value("kind")),
                      r.value("year").toString("—"), asText(r.value("title")),
                      r.value("level").toString("技术资料")});
        if (local) {
            auto filter = line({}, "筛选内置/在线已收录文献（题名、DOI、用途或编号）");
            connect(filter, &QLineEdit::textChanged, t, [t, entries](QString term) {
                int selected = -1;
                for (int i = 0; i < entries.size(); ++i) {
                    bool ok =
                        QString::fromUtf8(json(entries[i])).contains(term.trimmed(), Qt::CaseInsensitive);
                    t->setRowHidden(i, !ok);
                    if (ok && selected < 0)
                        selected = i;
                }
                t->setCurrentCell(selected, 0);
            });
            parent->addWidget(filter);
        }
        parent->addWidget(t);
        auto details = label("", "muted");
        parent->addWidget(details);
        auto current = [entries, t] { return entries.value(t->currentRow()); };
        auto open = button(
            "查看原文入口",
            [current] {
                Obj r = current();
                QUrl url(r.value("url").toString());
                if (safeAddress(url) && url.scheme() == "https")
                    QDesktopServices::openUrl(url);
            },
            "ghost");
        auto link = button(
            local ? "关联至项目" : "保存并关联",
            [this, current] {
                if (!current().isEmpty())
                    linkPaper(current());
            },
            "secondary", "plus");
        parent->addWidget(row({open, nullptr, link}));
        connect(t, &QTableWidget::currentCellChanged, t, [=](int, int, int, int) {
            auto r = current();
            open->setEnabled(!r.isEmpty());
            link->setEnabled(!r.isEmpty());
            details->setText(r.value("title").toString() + "    " + r.value("doi").toString() + "\n" +
                             r.value("use").toString() + "    " + r.value("limit").toString());
        });
        if (!entries.isEmpty())
            t->setCurrentCell(0, 0);
    };
    if (!results.isEmpty()) {
        QVector<Obj> records;
        for (auto v : results)
            records << v.toObject();
        buildList(onlineL, records, false);
    }
    onlineL->addWidget(rule());
    onlineL->addWidget(label("1.2 已收录科研文献与证据索引（58 篇内置 + 联网保存）", "heading"));
    auto ids = strings(p.value("sources").toArray());
    if (!ids.isEmpty())
        onlineL->addWidget(label("当前项目附加引用   " + ids.join("  ·  "), "status"));
    buildList(onlineL, db.papers(), true);

    onlineL->addWidget(rule());
    onlineL->addWidget(label("1.3 手工补充题录（DOI / HTTPS 原文）", "field"));
    auto title = line({}, "文献题名"), doi = line({}, "DOI 或 HTTPS 来源网址"),
         why = line({}, "已读章节、页码、用途或限制");
    onlineL->addWidget(row({title, doi}, 8));
    onlineL->addWidget(row({why, button("保存来源", [this, title, doi, why] {
                                auto d = doiOf(doi->text());
                                QUrl url(d.isEmpty() ? doi->text().trimmed() : "https://doi.org/" + d);
                                if (!safeAddress(url) || url.scheme() != "https" || url.hasQuery() ||
                                    title->text().trimmed().isEmpty() || why->text().trimmed().isEmpty()) {
                                    tip("请填题目、用途及 DOI 或不含查询串的 HTTPS 原始来源。", true);
                                    return;
                                }
                                linkPaper({{"title", title->text().trimmed()},
                                           {"url", url.toString()},
                                           {"doi", d},
                                           {"level", "人工登记"},
                                           {"use", why->text()}});
                            })},
                           8));

    // ── Tab 2: 库二 · 用户标准方法与自存 PDF 库（独立优先分区） ──
    auto tabUser = new QWidget;
    auto userL = column(tabUser, 16, 12);
    userL->addWidget(label("2.1 上传国家/行业标准或自存方法 PDF（与在线文献严格隔离 · 最高优先权）", "heading"));
    userL->addWidget(label(
        "用户自主放入的标准文件一定带有特定实验考量，系统用内置 pypdf 提取全文并独立建向量索引，AI 设计时优先采用。",
        "muted"));
    auto stdTitle = line("", "标准/文献标题（留空则自动使用文件名）");
    stdTitle->setObjectName("stdPdfTitle");
    auto stdNote = line("", "放入考虑/适用备注（例如：本公司钙片测定国标，优先按此条件）");
    stdNote->setObjectName("stdPdfNote");
    auto stdOcr = line("", "扫描件 OCR 校对文本（可选，若上传的 PDF 为纯扫描图片，可粘贴文字辅助索引）");
    stdOcr->setObjectName("stdPdfOcr");
    auto uploadBtn = button(
        "上传标准方法 / 文献 PDF",
        [this, stdTitle, stdNote, stdOcr] {
            const auto path = QFileDialog::getOpenFileName(this, "选择标准方法或文献 PDF", {}, "PDF 文档 (*.pdf)");
            if (path.isEmpty())
                return;
            const QString title =
                stdTitle->text().trimmed().isEmpty() ? QFileInfo(path).completeBaseName() : stdTitle->text().trimmed();
            Obj addReq{{"collection", "user_standards"},
                       {"path", path},
                       {"title", title},
                       {"note", stdNote->text().trimmed()},
                       {"tags", Arr{"user_standard"}},
                       {"storePath", vectorStorePath()}};
            if (!stdOcr->text().trimmed().isEmpty())
                addReq["ocrText"] = stdOcr->text().trimmed();
            request("vector_add_pdf", addReq, [this](Obj out) {
                request("vector_list",
                        {{"collection", "user_standards"}, {"storePath", vectorStorePath()}},
                        [this, out](Obj listOut) {
                            userStandards = listOut.value("items").toArray();
                            const bool needsOcr = out.value("needsOcr").toBool();
                            message = QString("已入库用户标准「%1」（%2 页 / %3 片段）%4")
                                          .arg(out.value("title").toString())
                                          .arg(out.value("pages").toInt())
                                          .arg(out.value("chunks").toInt())
                                          .arg(needsOcr ? " · 检测到扫描页，可在上方填入 OCR 校对文本后重传以增强检索。"
                                                        : "。");
                            render(10);
                        });
            });
        },
        "primary", "file");
    uploadBtn->setObjectName("uploadStandardPdfBtn");
    auto refreshStd = button(
        "刷新用户标准库",
        [this] {
            request("vector_list", {{"collection", "user_standards"}, {"storePath", vectorStorePath()}},
                    [this](Obj listOut) {
                        userStandards = listOut.value("items").toArray();
                        render(10);
                    });
        },
        "secondary");
    refreshStd->setObjectName("refreshStandardsBtn");
    userL->addWidget(row({stdTitle, stdNote}, 8));
    userL->addWidget(stdOcr);
    userL->addWidget(row({uploadBtn, refreshStd, nullptr}, 8));
    userL->addWidget(rule());
    userL->addWidget(label(QStringLiteral("2.2 已入库用户标准清单（%1 份）").arg(userStandards.size()), "heading"));
    if (userStandards.isEmpty()) {
        userL->addWidget(label("尚未上传用户标准 PDF。点击上方按钮上传后，将在本独立分区展示并优先参与 AI 检索。",
                               "muted"));
    } else {
        for (const auto& item : userStandards) {
            const auto it = item.toObject();
            const QString id = it.value("id").toString();
            const QString fname = QFileInfo(it.value("sourcePath").toString()).fileName();
            auto delBtn = button(
                "删除",
                [this, id] {
                    request("vector_delete", {{"id", id}, {"storePath", vectorStorePath()}}, [this](Obj) {
                        request("vector_list",
                                {{"collection", "user_standards"}, {"storePath", vectorStorePath()}},
                                [this](Obj listOut) {
                                    userStandards = listOut.value("items").toArray();
                                    render(10);
                                });
                    });
                },
                "ghost");
            auto rowBox = new QFrame;
            rowBox->setObjectName("stepsStrip");
            auto rl = column(rowBox, 8, 3);
            rl->addWidget(row({badge("用户标准库", "good"), label(it.value("title").toString(), "field"),
                               badge(QString("%1 页 · %2 段").arg(it.value("pages").toInt()).arg(it.value("chunks").toInt()),
                                     "neutral"),
                               nullptr, delBtn},
                              8));
            if (!fname.isEmpty() || !it.value("note").toString().isEmpty())
                rl->addWidget(label((fname.isEmpty() ? QString{} : "文件：" + fname + "    ") +
                                        (it.value("note").toString().isEmpty()
                                             ? QString{}
                                             : "备注：" + it.value("note").toString()),
                                    "micro"));
            userL->addWidget(rowBox);
        }
    }
    userL->addStretch();

    // ── Tab 3: 库三 · 闭环迭代经验记忆库（自动沉淀） ──
    auto tabLessons = new QWidget;
    auto lessL = column(tabLessons, 16, 12);
    lessL->addWidget(label("3.1 实验问题、边界条件与迭代反馈记忆（自动供后续设计参考）", "heading"));
    lessL->addWidget(label("每次迭代新方法或在实验步骤底部「记入经验记忆」写入的事实都会沉淀于此。", "muted"));
    auto lessBox = new QWidget;
    auto lessList = column(lessBox, 0, 8);
    lessList->addWidget(label("点击下方按钮加载本地 SQLite 向量库中的全部迭代经验记录。", "muted"));
    auto loadLessBtn = button(
        "查看本地经验记忆库",
        [this, lessList] {
            request("vector_list", {{"collection", "iteration_lessons"}, {"storePath", vectorStorePath()}},
                    [lessList](Obj listOut) {
                        while (auto* item = lessList->takeAt(0)) {
                            if (item->widget())
                                item->widget()->deleteLater();
                            delete item;
                        }
                        const auto arr = listOut.value("items").toArray();
                        if (arr.isEmpty()) {
                            lessList->addWidget(label("暂无已沉淀的实验迭代经验记录。", "muted"));
                            return;
                        }
                        for (const auto& v : arr) {
                            const auto o = v.toObject();
                            auto f = new QFrame;
                            f->setObjectName("stepsStrip");
                            auto fl = column(f, 8, 3);
                            fl->addWidget(row({badge("迭代经验", "warning"), label(o.value("title").toString(), "field"),
                                               nullptr, label(o.value("createdAt").toString().left(16), "micro")},
                                              8));
                            if (!o.value("note").toString().isEmpty())
                                fl->addWidget(label("记录：" + o.value("note").toString(), "muted"));
                            lessList->addWidget(f);
                        }
                    });
        },
        "secondary", "clock");
    lessL->addWidget(row({loadLessBtn, nullptr}));
    lessL->addWidget(lessBox);
    lessL->addStretch();

    tabs->addTab(tabOnline, "库一 · 在线文献库");
    tabs->addTab(tabUser, QStringLiteral("库二 · 用户标准 (%1)").arg(userStandards.size()));
    tabs->addTab(tabLessons, "库三 · 迭代经验库");
    body->addWidget(tabs);
    tip("双文献库与经验库物理分区存储于本地 SQLite 向量库，项目引用将随报告归档。");
}
void Workspace::modelChat(const Arr& messages, std::function<void(QString)> accept, bool designRequest) {
    if (model.trimmed().isEmpty() || messages.isEmpty())
        throw std::runtime_error("请检查模型名称和设计请求。");
    auto address = chatUrl(endpoint);
    if (token.trimmed().isEmpty() && provider != "兼容服务")
        throw std::runtime_error("请在模型接入页自行填写所选服务的密钥。");
    if (token.contains('\r') || token.contains('\n'))
        throw std::runtime_error("密钥中不能包含换行符。");
    QNetworkRequest r(address);
    r.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (!token.isEmpty())
        r.setRawHeader("Authorization", "Bearer " + token.trimmed().toUtf8());
    Obj payload{{"model", model.trimmed()}, {"messages", messages}, {"stream", true}};
    const QString tl = thinkingLevel.trimmed().toLower();
    const bool isDeepSeek =
        provider == "DeepSeek" && address.host().compare("api.deepseek.com", Qt::CaseInsensitive) == 0;
    if (isDeepSeek) {
        if (tl == "low" || tl == "medium" || tl == "high") {
            payload["thinking"] = Obj{{"type", "enabled"}};
        } else {
            payload["response_format"] = Obj{{"type", "json_object"}};
            payload["thinking"] = Obj{{"type", "disabled"}};
        }
    } else if (tl == "low" || tl == "medium" || tl == "high") {
        payload["reasoning_effort"] = tl;
    }
    sendWeb(
        r, json(payload),
        [this, accept, designRequest](Obj doc) {
            const auto choices = doc.value("choices").toArray();
            if (choices.isEmpty())
                return webProblem("接口未返回模型回复。请检查模型与接口是否兼容。", designRequest);
            const auto text =
                choices.first().toObject().value("message").toObject().value("content").toString();
            if (text.trimmed().isEmpty() || text.size() > 24000 ||
                (!token.isEmpty() && token.size() > 5 && text.contains(token)))
                return webProblem("模型回复为空、超长或含密钥，未采用。可检查模型设置后重试。",
                                  designRequest);
            accept(text);
        },
        {}, designRequest);
}
void Workspace::loadApiSettings() {
    if (testing || qEnvironmentVariable("QT_QPA_PLATFORM") == "offscreen")
        return;
    QSettings s("ChemPilot", "ChemPilot");
    const auto savedProv = s.value("ai/provider").toString();
    if (!savedProv.isEmpty())
        provider = savedProv;
    const QString group = "ai/" + provider + "/";
    if (s.contains(group + "model"))
        model = s.value(group + "model").toString();
    if (s.contains(group + "endpoint"))
        endpoint = s.value(group + "endpoint").toString();
    if (s.contains(group + "token"))
        token = s.value(group + "token").toString();
    if (s.contains(group + "thinkingLevel"))
        thinkingLevel = s.value(group + "thinkingLevel", "default").toString();
    if (s.contains("drivers/titrator"))
        titratorDriver = s.value("drivers/titrator").toString();
    if (s.contains("drivers/uvvis"))
        uvVisDriver = s.value("drivers/uvvis").toString();
}
void Workspace::saveApiSettings() {
    if (testing || qEnvironmentVariable("QT_QPA_PLATFORM") == "offscreen")
        return;
    QSettings s("ChemPilot", "ChemPilot");
    s.setValue("ai/provider", provider);
    const QString group = "ai/" + provider + "/";
    s.setValue(group + "model", model.trimmed());
    s.setValue(group + "endpoint", endpoint.trimmed());
    s.setValue(group + "token", token.trimmed());
    s.setValue(group + "thinkingLevel", thinkingLevel.trimmed().isEmpty() ? "default" : thinkingLevel.trimmed());
    s.setValue("drivers/titrator", titratorDriver);
    s.setValue("drivers/uvvis", uvVisDriver);
    s.sync();
}
void Workspace::aiPage() {
    auto l = card(body, "服务配置", "配置与密钥自动保存在本机（下次启动自动加载，不会写入工程文件或报告）。");
    QStringList providers = {"DeepSeek", "OpenAI", "兼容服务"};
    auto choose = select(providers, providers.indexOf(provider));
    auto modelEdit = line(model, "模型名称");
    auto url = line(endpoint, "https://…/v1 或 http://127.0.0.1:端口/v1");
    auto key = line(token, "自行填写 API key");
    key->setEchoMode(QLineEdit::Password);
    url->setReadOnly(provider != "兼容服务");
    connect(choose, &QComboBox::activated, choose, [this, providers](int i) {
        provider = providers.at(i);
        model = QStringList{"deepseek-flash", "gpt-4.1-mini", ""}.at(i);
        endpoint = QStringList{"https://api.deepseek.com", "https://api.openai.com/v1", ""}.at(i);
        token.clear();
        if (!testing && qEnvironmentVariable("QT_QPA_PLATFORM") != "offscreen") {
            QSettings s("ChemPilot", "ChemPilot");
            const QString group = "ai/" + provider + "/";
            if (s.contains(group + "model"))
                model = s.value(group + "model").toString();
            if (s.contains(group + "endpoint"))
                endpoint = s.value(group + "endpoint").toString();
            if (s.contains(group + "token"))
                token = s.value(group + "token").toString();
            thinkingLevel = s.value(group + "thinkingLevel", "default").toString();
            s.setValue("ai/provider", provider);
        }
        render();
    });
    connect(modelEdit, &QLineEdit::textChanged, modelEdit, [this](QString text) {
        model = text;
        saveApiSettings();
    });
    connect(key, &QLineEdit::textChanged, key, [this](QString text) {
        token = text.trimmed();
        saveApiSettings();
    });
    connect(url, &QLineEdit::textChanged, url, [this](QString text) {
        endpoint = text.trimmed();
        saveApiSettings();
    });
    const QStringList thinkKeys{"default", "off", "low", "medium", "high"};
    const QStringList thinkLabels{"默认（模型自决）", "关闭思考（快速）", "低思考 (low)", "中思考 (medium)",
                                  "高思考 (high · 更强/略慢)"};
    auto thinkSel = select(thinkLabels, qMax(0, thinkKeys.indexOf(thinkingLevel)));
    thinkSel->setObjectName("aiThinkingLevel");
    connect(thinkSel, &QComboBox::activated, thinkSel, [this, thinkKeys](int i) {
        thinkingLevel = thinkKeys.value(i, "default");
        saveApiSettings();
    });
    l->addWidget(row({field("模型提供方", choose), field("模型标识", modelEdit), field("思考等级", thinkSel)}));
    l->addWidget(field("API 根地址或完整 chat/completions 地址", url));
    l->addWidget(field("访问密钥", key));

    auto loadProfiles = []() -> Arr {
        if (qEnvironmentVariable("QT_QPA_PLATFORM") == "offscreen")
            return {};
        QSettings s("ChemPilot", "ChemPilot");
        const auto doc = QJsonDocument::fromJson(s.value("ai/profiles").toByteArray());
        return doc.isArray() ? doc.array() : Arr{};
    };
    auto saveProfiles = [](const Arr& arr) {
        if (qEnvironmentVariable("QT_QPA_PLATFORM") == "offscreen")
            return;
        QSettings s("ChemPilot", "ChemPilot");
        s.setValue("ai/profiles", QJsonDocument(arr).toJson(QJsonDocument::Compact));
        s.sync();
    };

    l->addWidget(row(
        {button(
             "保存并添加到多模型列表",
             [this, loadProfiles, saveProfiles] {
                 saveApiSettings();
                 if (model.trimmed().isEmpty()) {
                     tip("请先填写模型名称。", true);
                     return;
                 }
                 Arr list = loadProfiles();
                 const QString labelName = provider + " · " + model.trimmed();
                 Obj entry{{"name", labelName},
                           {"provider", provider},
                           {"model", model.trimmed()},
                           {"endpoint", endpoint.trimmed()},
                           {"token", token.trimmed()},
                           {"thinkingLevel", thinkingLevel}};
                 bool replaced = false;
                 for (int i = 0; i < list.size(); ++i) {
                     const auto o = list.at(i).toObject();
                     if (o.value("provider").toString() == provider &&
                         o.value("model").toString() == model.trimmed() &&
                         o.value("endpoint").toString() == endpoint.trimmed()) {
                         list[i] = entry;
                         replaced = true;
                         break;
                     }
                 }
                 if (!replaced)
                     list.append(entry);
                 saveProfiles(list);
                 tip("已保存「" + labelName + "」到多模型列表，可随时一键切换。");
                 render();
             },
             "primary", "plus"),
         button(
             "测试 AI 连通性",
             [this] {
                 if (activeReply || lab.busy())
                     return;
                 saveApiSettings();
                 tip("正在测试所选 AI 服务连通性…");
                 modelChat(
                     Arr{Obj{{"role", "user"}, {"content", "Reply OK"}}},
                     [this](QString reply) {
                         tip("AI 连通测试成功：" + reply.trimmed().left(40));
                     },
                     false);
             },
             "secondary", "check"),
         button(
             "清除当前密钥",
             [this, key] {
                 key->clear();
                 token.clear();
                 saveApiSettings();
                 tip("已清除本机保存的当前服务商密钥。");
             },
             "ghost"),
         nullptr},
        10));

    const Arr savedList = testing ? Arr{} : loadProfiles();
    auto multi = card(body, "已保存的多模型配置（一键切换）",
                      "可同时添加 DeepSeek、OpenAI、兼容中转或本地模型，点击「切换使用」立即生效。");
    if (savedList.isEmpty()) {
        multi->addWidget(label("暂无已保存配置。填写上方信息后点「保存并添加到多模型列表」即可同时管理多个 LLM。",
                               "muted"));
    } else {
        for (int i = 0; i < savedList.size(); ++i) {
            const auto item = savedList.at(i).toObject();
            const bool active = item.value("provider").toString() == provider &&
                                item.value("model").toString() == model.trimmed() &&
                                item.value("endpoint").toString() == endpoint.trimmed();
            auto rowFrame = new QFrame;
            rowFrame->setStyleSheet(
                active ? "QFrame { background:#F0FDFA; border:1px solid #0D9488; border-radius:10px; }"
                       : "QFrame { background:#F8FAFC; border:1px solid #E2E8F0; border-radius:10px; }");
            auto rl = new QHBoxLayout(rowFrame);
            rl->setContentsMargins(12, 9, 12, 9);
            rl->setSpacing(10);
            rl->addWidget(badge(active ? "当前使用" : item.value("provider").toString(), active ? "ok" : "info"));
            rl->addWidget(label(item.value("model").toString(), "heading"));
            const QString itThink = item.value("thinkingLevel").toString("default");
            if (itThink != "default")
                rl->addWidget(badge("思考:" + itThink, "neutral"));
            const auto ep = item.value("endpoint").toString();
            rl->addWidget(label(ep.size() > 30 ? ep.left(30) + "…" : ep, "muted"), 1);
            if (!active) {
                rl->addWidget(button(
                    "切换使用",
                    [this, item] {
                        provider = item.value("provider").toString();
                        model = item.value("model").toString();
                        endpoint = item.value("endpoint").toString();
                        token = item.value("token").toString();
                        thinkingLevel = item.value("thinkingLevel").toString("default");
                        saveApiSettings();
                        tip("已切换至模型：" + provider + " · " + model);
                        render();
                    },
                    "secondary"));
            }
            rl->addWidget(button(
                "删除",
                [this, i, loadProfiles, saveProfiles] {
                    Arr next = loadProfiles();
                    if (i >= 0 && i < next.size()) {
                        next.removeAt(i);
                        saveProfiles(next);
                        tip("已从多模型列表中移除该配置。");
                        render();
                    }
                },
                "ghost"));
            multi->addWidget(rowFrame);
        }
    }
    auto panel = card(body, "自动设计范围",
                      "只在任务页点击使用所选模型时发送。模型会提出可执行参数、比较计算结果，并据预实验数据"
                      "决定送审、修订或暂停。");
    panel->addWidget(
        label("支持流式 SSE 输出与失败自动纠错重试。仅操作模拟器。复用无需模型。", "status"));
    panel->addWidget(label("发送研究需求、基质、情景参数、已选题录、程序计算的候选比较与质控摘要。请先从需"
                           "求和基质中移除敏感内容。不会上传文件原件、真实库存、样品号或操作人字段。",
                           "muted"));
    if (p.contains("aiReview"))
        panel->addWidget(button(
            "查看旧版文字评议",
            [this] {
                dialogText(this, "历史评议", p.value("aiReview").toObject().value("answer").toString());
            },
            "ghost"));
    action("返回当前项目", [this] {
        saveApiSettings();
        manualEditor = false;
        go(p.contains("basis") ? 14 : 0);
    });
    tip("AI 配置自动保存于本机用户目录，平时做分析无需反复填写。");
}
void Workspace::devicePage() {
    auto drvCard = card(body, "仪器驱动选择（自动滴定仪 & UV-Vis）",
                        "在这里一次性选好仪器驱动，分析工作流中自动沿用。当前内置虚拟仪器作为测试驱动运行。");
    const QStringList titIds = {"sim_titrator_v1", "hw_titrator_serial"};
    const QStringList titNames = {"内置测试驱动 · 虚拟自动电位滴定仪（SIMULATED）",
                                  "真实滴定仪接口模板（RS-232 / SCPI · 待接入）"};
    const QStringList uvIds = {"sim_uvvis_v1", "hw_uvvis_visa"};
    const QStringList uvNames = {"内置测试驱动 · 虚拟 UV-Vis 分光光度计（SIMULATED）",
                                 "真实 UV-Vis 接口模板（USB / VISA · 待接入）"};
    auto titBox = select(titNames, qMax(0, titIds.indexOf(titratorDriver)));
    titBox->setObjectName("titratorDriverSelect");
    auto uvBox = select(uvNames, qMax(0, uvIds.indexOf(uvVisDriver)));
    uvBox->setObjectName("uvVisDriverSelect");
    connect(titBox, &QComboBox::activated, titBox, [this, titIds](int idx) {
        titratorDriver = titIds.value(idx, "sim_titrator_v1");
        saveApiSettings();
        tip(titratorDriver == "sim_titrator_v1"
                ? "已选择自动滴定仪测试驱动（虚拟仿真）。"
                : "已选中真实滴定仪接口模板，接入物理设备请参照 docs/drivers.md。",
            titratorDriver != "sim_titrator_v1");
    });
    connect(uvBox, &QComboBox::activated, uvBox, [this, uvIds](int idx) {
        uvVisDriver = uvIds.value(idx, "sim_uvvis_v1");
        saveApiSettings();
        tip(uvVisDriver == "sim_uvvis_v1"
                ? "已选择 UV-Vis 测试驱动（虚拟仿真）。"
                : "已选中真实 UV-Vis 接口模板，接入物理设备请参照 docs/drivers.md。",
            uvVisDriver != "sim_uvvis_v1");
    });
    drvCard->addWidget(row({field("自动滴定仪驱动", titBox), field("UV-Vis 分光光度计驱动", uvBox)}, 14));
    auto statusLbl = label("点击「自检已注册驱动」可实时查看后端驱动注册表状态。", "muted");
    drvCard->addWidget(statusLbl);
    drvCard->addWidget(row(
        {button(
             "自检已注册驱动",
             [this, statusLbl] {
                 if (lab.busy())
                     return;
                 request("list_drivers", {}, [this, statusLbl](Obj res) {
                     const int tCount = res.value("titrator").toArray().size();
                     const int uCount = res.value("uvvis").toArray().size();
                     statusLbl->setText(
                         QStringLiteral("驱动注册表正常：已发现 %1 个滴定仪驱动、%2 个 UV-Vis 驱动（当前启用：%3 / %4）。")
                             .arg(tCount)
                             .arg(uCount)
                             .arg(titratorDriver, uvVisDriver));
                     tip("设备驱动自检通过。");
                 });
             },
             "secondary", "check"),
         nullptr}));

    auto docCard = card(body, "真机驱动接入说明",
                        "接入 Metrohm、Mettler Toledo、Shimadzu、Agilent 等真实设备时，请按统一协议实现并注册。");
    docCard->addWidget(label("• 接口定义：lab/drivers.py（TitratorDriver / UvVisDriver 抽象基类与注册函数）", "body"));
    docCard->addWidget(label("• 接入文档：docs/drivers.md（完整生命周期、急停幂等与安全隔离规范）", "body"));
    docCard->addWidget(label("• 来源隔离：测试驱动标注 SIMULATED，真实硬件驱动标注 MEASURED，互不混淆。", "muted"));
    action("返回当前项目", [this] { go(p.contains("basis") ? 14 : 0); });
    tip("设备驱动配置已持久化在本机，平时分析无需重复选择。");
}
