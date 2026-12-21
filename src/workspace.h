#pragma once
#include "activity.h"
#include "lab.h"
#include "store.h"
#include "ui.h"

#include <QMainWindow>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QProgressBar>
#include <QScrollArea>
#include <QTimer>

class Workspace final : public QMainWindow {
public:
    explicit Workspace(const QString& folder);
    bool workflowTest(const QString& output, bool capture);
    bool designerTest(const QString& folder, bool capture);
    bool networkTest(const QString& endpoint);
    bool assayExample(const QString& folder, bool runTest);
    bool reviewExample(const QString& folder, QString key);
    bool reviewPreview(const QString& folder);

protected:
    void closeEvent(QCloseEvent*) override;

private:
    Store db;
    Lab lab;
    QNetworkAccessManager web;
    QPointer<QNetworkReply> activeReply;
    Obj p;
    int page = 0;
    bool running = false, paused = false, saving = false, testing = false;
    QString message, errorText;
    QTimer autosave;
    QVBoxLayout* body = nullptr;
    QWidget *sheet = nullptr, *footer = nullptr, *navigation = nullptr, *bar = nullptr;
    QScrollArea* scroll = nullptr;
    ActivityStrip* activity = nullptr;
    void localActivity(const QString& command, const Obj& input);
    void webActivity(bool modelRequest, bool designRequest);
    void webProblem(QString reason, bool designRequest, bool cancelled = false);
    void designNotice(const Obj& work);
    QLabel *status = nullptr, *feedback = nullptr;
    QPushButton *nextButton = nullptr, *backButton = nullptr, *stopButton = nullptr;
    QComboBox* selector = nullptr;
    QList<QPushButton*> nav;
    QProgressBar* progress = nullptr;
    QTableWidget* entryTable = nullptr;
    QString provider = "DeepSeek", model = "deepseek-flash", endpoint = "https://api.deepseek.com", token;
    QString query, engine = "Crossref", openAlexKey;
    bool manualEditor = false;
    bool pauseAtPilot = false, expandedReview = false, searchOnDesign = false;
    QString designSearchTerm, testSearchUrl;
    void compactReview(const Obj& state);
    Arr results;
    bool inventoryDemo = false;
    int selectedRun = 0;
    QString lastExport, selectedPlan;
    Obj cfg() const;
    void frame();
    void selectProject(QString key);
    void updateSelector();
    void render(int step = -1);
    void go(int step);
    void action(QString text, ui::Fn f, bool enabled = true, QString icon = "arrow");
    void tip(QString text, bool error = false);
    void save();
    void flush();
    void draft(QString key, QJsonValue value);
    void discard();
    void revise(QString reason, int keep = 0);
    void remember(QString key, QJsonValue value, QString log);
    void request(QString cmd, Obj extra, std::function<void(Obj)> done);
    void busy(bool value);
    void makeDesign(int jump = 1, ui::Fn after = {});
    void simulate();
    void prepare();
    void experiment(QString stage);
    void sign();
    void batch();
    void queueOne();
    void finishBatch();
    void finishReport(QString path = {});
    void saveAs();
    void stop();
    void nextBatch();
    void plansPage();
    void newRoutine(const Obj& parent, Obj config, bool runNow);
    void qualifyRoutine(bool runNow);
    void derive(const Obj& parent);
    void openPhoto();
    void newProject(QString title = {});
    void taskPage();
    bool pilotSelectionActive() const;
    void pilotPage(const Obj& state);
    void choosePilot(const Obj& state, QString mode);
    void resumeDesign(Obj pending);
    void designIssue(const QString& message);
    void directMeasurement(QString mode);
    bool showBrief = false;
    void designPage();
    void comparisonCard();
    void compareConditions();
    void applyComparison(Obj result, int index);
    void simulationPage();
    void preparationPage();
    void experimentPage();
    void reviewPage();
    void batchPage();
    void reportPage();
    void diagnostics(QVBoxLayout* where, const Obj& obj);
    void labsheet(QVBoxLayout* where, const QString& stage, int count, const Obj& trial = {});
    Arr manualRows(int count) const;
    void linkPaper(Obj paper);
    void libraryPage();
    void stockPage();
    void sourcePage();
    void aiPage();
    void studyPage();
    void historyPage();
    void stockDialog();
    void addMethod();
    void importDoc();
    void lookup(QString local = {});
    void modelChat(const Arr& messages, std::function<void(QString)> accept, bool designRequest = false);
    void manualTaskPage();
    void beginDesign(bool external);
    void startDesign(bool external, const Obj& retrieval = {});
    void findDesignPapers(const QString& term);
    void designTurn(Obj request);
    void handleTurn(Obj output);
    void sendDesignTurn(Obj pending);
    void installDesign(Obj state);
    void designRecord(const Obj& state, bool pending = false);
    void evaluationCard();
    void judgeStudy();
    void evaluateMethods(Arr ids, int count);
    void sendWeb(QNetworkRequest request, QByteArray post, std::function<void(Obj)> onOk,
                 std::function<void(QString)> fallback = {}, bool designRequest = false);
    void analysisCard(const Obj& record, QString title);
    void changeControl(QString option);
    void transferPhoto(Obj state, const QImage& image);
    QLineEdit* edit(QString key, QString hint = {});
    QPlainTextEdit* area(QString key, int height = 94);
    QDoubleSpinBox* num(QString key, double low, double high, int decimals = 2, QString unit = {});
    QComboBox* choice(QString key, QStringList names, QStringList keys);
    void refreshIntake();
    void reveal(QString control);
    void warn(QString reason);
    void guard(ui::Fn action);
};
