#pragma once
#include "chem.h"

#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QWidget>
#include <functional>
#include <optional>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QTableWidget;

class Plot : public QWidget {
public:
    using QWidget::QWidget;
    std::vector<chem::Point> points;
    std::vector<chem::Point> unknownPoints;
    std::optional<chem::Line> line;
    QString xLabel, yLabel, subtitle;
    bool showResiduals = false;
    void paintEvent(QPaintEvent*) override;
};

struct Region {
    QRect area;
    chem::RGB color{};
    double clipped = 0.0;
    double concentration = 0.0; // 0 blank, positive standard, negative unknown
    QString label;
    chem::RegionStats stats{};
    chem::QcReport qc{};
    std::optional<double> estimate;
    QString verdictZh;
    chem::Decision decision = chem::Decision::Insufficient;
    bool needsConfirm = false;
};

Region readRegion(const QImage& image, QRect area, double concentration, const QString& label = {});

std::vector<QRect> suggestGridRois(QSize imageSize, int rows, int cols, double marginRatio = 0.06,
                                   double insetRatio = 0.22);
std::vector<QRect> detectColorRois(const QImage& image, int expectedCount = 6, int rows = 0, int cols = 0);
std::vector<Region> buildRegionsFromRois(const QImage& image, const std::vector<QRect>& rois,
                                         const std::vector<double>& standardConcs = {0, 10, 20, 30, 40});

struct DemoPhotoBundle {
    QImage image;
    std::vector<Region> regions;
    double threshold = 25.0;
    double margin = 3.0;
    QString originTag = "SIMULATED DEMO";
    QString descriptionZh;
};

DemoPhotoBundle generateDemoColorPhoto(const QString& scenario = "fe_screening");

class Photo : public QWidget {
public:
    using QWidget::QWidget;
    QImage image;
    std::vector<Region> regions;
    int selectedIndex = -1;
    std::function<void(QRect)> selected;
    std::function<void(int)> regionClicked;

private:
    QRect frame;
    QPoint start, end;
    bool drawing = false;
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
};

class SmartColorWidget : public QWidget {
public:
    explicit SmartColorWidget(QWidget* parent = nullptr, double threshold = 25.0, double margin = 3.0);

    void loadDemoPhoto(const QString& scenario = "fe_screening");
    bool loadPhotoFile(const QString& path);
    int loadPhotoBatch(const QStringList& paths);
    void runAutoRoi();
    void applyGridRoi(int rows, int cols);
    void configureFromSpec(const QJsonObject& spec);
    void recalculate();

    const chem::ColorAnalysisResult& lastAnalysis() const {
        return analysis_;
    }
    const QImage& currentImage() const {
        return photo_->image;
    }
    QJsonObject buildProjectState() const;
    QJsonObject buildPrecisionHandoff() const;

    std::function<void(QJsonObject state, QImage image)> onAttachToProject;
    std::function<void(QJsonObject handoff)> onRequestPrecisionConfirm;

private:
    Photo* photo_ = nullptr;
    Plot* plot_ = nullptr;
    QComboBox *role_ = nullptr, *modelSelect_ = nullptr, *gridPreset_ = nullptr;
    QDoubleSpinBox *conc_ = nullptr, *threshold_ = nullptr, *margin_ = nullptr;
    QLabel *originBadge_ = nullptr, *summaryLabel_ = nullptr, *modelReason_ = nullptr, *qcBanner_ = nullptr;
    QTableWidget* table_ = nullptr;
    QWidget* batchPanel_ = nullptr;
    QLabel* batchSummary_ = nullptr;
    QTableWidget* batchTable_ = nullptr;
    QStringList batchPaths_;
    QJsonArray batchResults_;
    QPushButton *attachBtn_ = nullptr, *confirmBtn_ = nullptr;
    QString originTag_ = "SIMULATED DEMO";
    QString photoDigest_;
    QString unitLabel_ = "mg/L";
    std::vector<double> standardLadder_{0, 10, 20, 30, 40};
    chem::ColorAnalysisResult analysis_;
};
