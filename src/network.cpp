#include "workspace.h"

#include <QDate>
#include <QDesktopServices>
#include <QHeaderView>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSet>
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
    req.setRawHeader("User-Agent", "ChemPilot/0.7 (analytical research desktop)");
    req.setRawHeader("Accept", "application/json");
    req.setTransferTimeout(post.isEmpty() ? 22000 : 90000);
    bool enable = nextButton->isEnabled();
    busy(true);
    webActivity(!post.isEmpty(), designRequest);
    tip("正在等待所选服务响应…");
    auto r = post.isEmpty() ? web.get(req) : web.post(req, post);
    activeReply = r;
    auto bytes = std::make_shared<QByteArray>();
    connect(r, &QNetworkReply::readyRead, r, [bytes, r] {
        bytes->append(r->readAll());
        if (bytes->size() > 4000000) {
            r->setProperty("oversize", true);
            r->abort();
        }
    });
    connect(r, &QNetworkReply::finished, this, [this, r, bytes, done, enable, fallback, designRequest] {
        r->deleteLater();
        activeReply = nullptr;
        busy(false);
        nextButton->setEnabled(enable);
        auto code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        auto failed = [&](QString why, bool cancelled = false) {
            guard([&] {
                if (fallback && !cancelled)
                    fallback(why);
                else
                    webProblem(why, designRequest, cancelled);
            });
        };
        if (r->property("oversize").toBool())
            return failed("响应过大，已停止读取。可缩小本次任务范围。");
        if (r->error() == QNetworkReply::OperationCanceledError)
            return failed("已取消本次请求。", true);
        if (r->error() == QNetworkReply::TimeoutError)
            return failed("等待服务响应超时。请检查网络或稍后重试。");
        if (code < 200 || code > 299 || r->error() != QNetworkReply::NoError) {
            if (!code)
                return failed("未能连接到服务。请检查网络、证书与服务地址。");
            QString reason = code == 401 || code == 403  ? "请在设置中检查密钥与访问权限。"
                             : code == 402               ? "服务额度不足，请检查账户余额。"
                             : code == 429               ? "请求频率或额度受限，请稍后重试。"
                             : code >= 500               ? "服务暂时不可用，请稍后重试。"
                             : code >= 300 && code < 400 ? "为保护密钥，未自动跳转，请检查服务地址。"
                                                         : "请检查服务地址、请求格式和模型名称。";
            return failed(QString("HTTP %1 · ").arg(code) + reason);
        }
        bytes->append(r->readAll());
        auto doc = QJsonDocument::fromJson(*bytes);
        if (!doc.isObject())
            return failed("服务未返回有效 JSON，请核对接口地址和服务状态。");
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
    auto l = card(body, "在线检索", "主动查询时，仅发送检索词和所需的服务凭据。题录需回到原文核对。");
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
    l->addWidget(row({service, term, find}));
    l->addWidget(key);
    auto buildList = [this](QVBoxLayout* parent, QVector<Obj> entries, bool local) {
        auto t = table({"来源", "年份", "题名", "阅读程度"}, entries.size(), local ? 7 : 5);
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
            auto filter = line({}, "在本地搜索题名、DOI、用途或编号");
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
        buildList(l, records, false);
    }
    auto local = card(body, "本地证据库",
                      "内置论文、方法和技术来源。文献全文保留于个人研究库，公开应用仅含题录与用途说明。");
    auto ids = strings(p.value("sources").toArray());
    if (!ids.isEmpty())
        local->addWidget(label("项目附加引用   " + ids.join("  ·  "), "status"));
    buildList(local, db.papers(), true);
    auto add = card(body, "手工补充");
    auto title = line({}, "文献题名"), doi = line({}, "DOI 或 HTTPS 来源网址"),
         why = line({}, "已读章节、页码、用途或限制");
    add->addWidget(title);
    add->addWidget(doi);
    add->addWidget(why);
    add->addWidget(row({nullptr, button("保存来源", [this, title, doi, why] {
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
                        })}));
    tip("题录按 DOI 去重。项目引用将随报告归档。");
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
    Obj payload{{"model", model.trimmed()}, {"messages", messages}, {"stream", false}};
    if (provider == "DeepSeek" && address.host().compare("api.deepseek.com", Qt::CaseInsensitive) == 0) {
        payload["response_format"] = Obj{{"type", "json_object"}};
        payload["thinking"] = Obj{{"type", "disabled"}};
    }
    sendWeb(
        r, json(payload),
        [this, accept, designRequest](Obj doc) {
            const auto choices = doc.value("choices").toArray();
            if (choices.isEmpty())
                return webProblem("接口未返回模型回复。请检查模型与接口是否兼容。", designRequest);
            const auto text =
                choices.first().toObject().value("message").toObject().value("content").toString();
            if (text.trimmed().isEmpty() || text.size() > 18000 ||
                (!token.isEmpty() && token.size() > 5 && text.contains(token)))
                return webProblem("模型回复为空、超长或含密钥，未采用。可检查模型设置后重试。",
                                  designRequest);
            accept(text);
        },
        {}, designRequest);
}
void Workspace::aiPage() {
    auto l = card(body, "服务配置", "密码框内容只在本次会话中使用。切换提供商或更改地址会清空密钥。");
    QStringList providers = {"DeepSeek", "OpenAI", "兼容服务"};
    auto choose = select(providers, providers.indexOf(provider));
    auto modelEdit = line(model, "模型名称");
    auto url = line(endpoint, "https://…/v1 或 http://127.0.0.1:端口/v1");
    auto key = line(token, "自行填写 API key");
    key->setEchoMode(QLineEdit::Password);
    url->setReadOnly(provider != "兼容服务");
    connect(choose, &QComboBox::activated, choose, [this, providers](int i) {
        provider = providers.at(i);
        token.clear();

        model = QStringList{"deepseek-flash", "gpt-4.1-mini", ""}.at(i);
        endpoint = QStringList{"https://api.deepseek.com", "https://api.openai.com/v1", ""}.at(i);
        render();
    });
    connect(modelEdit, &QLineEdit::textChanged, modelEdit, [this](QString text) { model = text; });
    connect(key, &QLineEdit::textChanged, key, [this](QString text) { token = text.trimmed(); });
    connect(url, &QLineEdit::textChanged, url, [this, key](QString text) {
        endpoint = text.trimmed();
        key->clear();
    });
    l->addWidget(row({field("模型提供方", choose), field("模型标识", modelEdit)}));
    l->addWidget(field("API 根地址或完整 chat/completions 地址", url));
    l->addWidget(field("访问密钥", key));
    auto panel = card(body, "自动设计范围",
                      "只在任务页点击使用所选模型时发送。模型会提出可执行参数、比较计算结果，并据预实验数据"
                      "决定送审、修订或暂停。");
    panel->addWidget(
        label("通常 3 次请求，允许 1 轮修订和 1 次自动纠错。仅操作模拟器。复用无需模型。", "status"));
    panel->addWidget(label("发送研究需求、基质、情景参数、已选题录、程序计算的候选比较与质控摘要。请先从需"
                           "求和基质中移除敏感内容。不会上传文件原件、真实库存、样品号或操作人字段。",
                           "muted"));
    panel->addWidget(button("清除本次密钥", [key] { key->clear(); }, "ghost"));
    if (p.contains("aiReview"))
        panel->addWidget(button(
            "查看旧版文字评议",
            [this] {
                dialogText(this, "历史评议", p.value("aiReview").toObject().value("answer").toString());
            },
            "ghost"));
    action("返回设计入口", [this] {
        manualEditor = false;
        go(p.contains("basis") ? 14 : 0);
    });
    tip("API 密钥只在当前程序进程中使用。");
}
