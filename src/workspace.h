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
    bool uxPreviewTest(const QString& folder);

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
    QWidget *sheet = nullptr, *footer = nullptr, *navigation = nullptr, *bar = nullptr, *stepper = nullptr;
    QScrollArea* scroll = nullptr;
    ActivityStrip* activity = nullptr;
    void localActivity(const QString& command, const Obj& input);
    void webActivity(bool modelRequest, bool designRequest);
    void webProblem(QString reason, bool designRequest, bool cancelled = false);
    void designNotice(const Obj& work);
    QLabel *status = nullptr, *feedback = nullptr, *projectTitle = nullptr;
    QVBoxLayout* projectList = nullptr;
    QWidget* projectDrawer = nullptr;
    QPushButton* projectToggle = nullptr;
    QLineEdit* projectSearch = nullptr;
    bool projectDrawerOpen = true;
    QPushButton *nextButton = nullptr, *backButton = nullptr, *stopButton = nullptr;
    QComboBox* selector = nullptr;
    QList<QPushButton*> nav;
    QProgressBar* progress = nullptr;
    QTableWidget* entryTable = nullptr;
    QString provider = "DeepSeek", model = "deepseek-flash", endpoint = "https://api.deepseek.com", token;
    QString thinkingLevel = "default";
    QString titratorDriver = "sim_titrator_v1", uvVisDriver = "sim_uvvis_v1";
    QString query, engine = "Crossref", openAlexKey;
    bool manualEditor = false;
    bool pauseAtPilot = false, expandedReview = false, searchOnDesign = false, singleRepairLimit = false;
    QString designSearchTerm, testSearchUrl;
    void compactReview(const Obj& state);
    void beginnerSopCard(QVBoxLayout* host, const Obj& design, const QString& stageFilter = "",
                         bool startCollapsed = false, const Obj& exportSource = Obj());
    void precisionEstimateCard(QVBoxLayout* host, const Obj& design, const Obj& config);
    void standardizationCard(QVBoxLayout* host, const Obj& design, const Obj& config);
    void iterateMethodCard(QVBoxLayout* host, const Obj& sourceProject);
    void memoryNoteBar(QVBoxLayout* host, const QString& stageTag);
    bool promptTestDriverParams(const QString& stageLabel, Obj& targetCfg);
    Arr standardizationsForPrep() const;
    Arr results;
    bool inventoryDemo = false;
    int selectedRun = 0;
    QString lastExport, selectedPlan;
    QString vectorStorePath() const {
        return db.path + "/vectors.db";
    }
    Arr vectorHits, userStandards;
    QString vectorQueryText;
    int vectorScopeIndex = 0;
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
    void openSmartColor();
    void newProject(QString title = {});
    void taskPage();
    bool pilotSelectionActive() const;
    void pilotPage(const Obj& state);
    void choosePilot(const Obj& state, QString mode);
    void choosePilotModes(const Obj& state, QString prepMode, QString titMode);
    void resumeDesign(Obj pending);
    void designIssue(const QString& message);
    void directMeasurement(QString mode);
    void directMeasurementModes(QString prepMode, QString titMode);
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
    void devicePage();
    void loadApiSettings();
    void saveApiSettings();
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
    void handoffColorimetry(Obj state, const QImage& image);
    void guideBanner(const QString& text, const QString& tag = "当前步骤指引");
    void applyStarter(const QString& title, const QString& taskText, const QString& matrixText,
                      const QString& sampleText);
    QLineEdit* edit(QString key, QString hint = {});
    QPlainTextEdit* area(QString key, int height = 94);
    QTextEdit* richArea(QString key, int height = 180);
    QDoubleSpinBox* num(QString key, double low, double high, int decimals = 2, QString unit = {});
    QComboBox* choice(QString key, QStringList names, QStringList keys);
    void refreshIntake();
    void reveal(QString control);
    void warn(QString reason);
    void guard(ui::Fn action);
};
