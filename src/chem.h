#pragma once
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace chem {
struct Point {
    double x, y;
};
struct Line {
    double m, b, r2, low, high;
    double evaluate(double x) const {
        return m * x + b;
    }
    double inverse(double response) const;
};
Line fit(const std::vector<Point>& points);
using RGB = std::array<double, 3>;
double absorbance(const RGB& blank, const RGB& sample, const RGB& weights);

enum class Decision { Low, High, Confirm, Insufficient, Repeat };
Decision screen(double estimate, double threshold, double margin, double low, double high, bool qc);

struct RegionStats {
    RGB mean{};
    RGB median{};
    RGB stddev{};
    double effectiveRatio = 1.0; // fraction of non-clipped, non-glare, non-dark pixels
    double glareRatio = 0.0;     // fraction of pixels with max(R,G,B) >= 252
    double darkRatio = 0.0;      // fraction of pixels with max(R,G,B) <= 15 or min(R,G,B) == 0
    double clippedRatio = 0.0;   // fraction of pixels with min==0 or max==255
    int pixelCount = 0;
};

struct QcReport {
    bool passed = true;
    bool usableForCalibration = true;
    std::vector<std::string> warnings;
    std::string summaryZh;
};

QcReport evaluateRegionQc(const RegionStats& stats, bool isBlank = false);

enum class ColorModelKind {
    Auto,
    LogR,
    LogG,
    LogB,
    LogWeightedRGB,
    DirectR,
    DirectG,
    DirectB,
    DirectWeightedRGB
};

struct ColorSample {
    std::string label;
    double concentration = 0.0; // 0 = blank, >0 = standard, <0 = unknown
    RegionStats stats{};
    QcReport qc{};
};

struct ModelCandidate {
    ColorModelKind kind = ColorModelKind::LogB;
    std::string id;
    std::string nameZh;
    RGB weights{0, 0, 1};
    bool isAbsorbance = true;
    bool valid = false;
    double r2 = 0.0;
    double loocvRmse = 0.0;
    double trainRmse = 0.0;
    std::string rejectReasonZh;
};

struct ColorModelResult {
    bool ok = false;
    ColorModelKind kind = ColorModelKind::LogB;
    std::string id;
    std::string nameZh;
    std::string formulaZh;
    std::string reasonZh;
    RGB weights{0, 0, 1};
    bool isAbsorbance = true;
    Line line{};
    double loocvRmse = 0.0;
    double trainRmse = 0.0;
    bool degraded = false;
    std::vector<Point> points;
    std::vector<double> residuals;
    std::vector<ModelCandidate> candidates;
    std::string errorZh;
};

struct SampleAnalysis {
    int index = 0;
    std::string label;
    double concentration = 0.0;
    double signal = 0.0;
    bool hasEstimate = false;
    double estimate = 0.0;
    bool outOfRange = false;
    bool needsPrecisionConfirm = false;
    Decision decision = Decision::Insufficient;
    std::string verdictZh;
    QcReport qc{};
};

struct ColorAnalysisResult {
    bool ok = false;
    std::string errorZh;
    QcReport calibrationQc{};
    ColorModelResult model{};
    std::vector<SampleAnalysis> samples;
    double calLow = 0.0;
    double calHigh = 0.0;
    int unknownCount = 0;
    int confirmCount = 0;
    int repeatCount = 0;
    std::string summaryZh;
};

std::string decisionLabelZh(Decision d, bool outOfRange = false);
ColorModelResult selectBestColorModel(const std::vector<ColorSample>& standards);
ColorAnalysisResult analyzeColorimetry(const std::vector<ColorSample>& samples, double threshold,
                                       double margin, ColorModelKind preferred = ColorModelKind::Auto,
                                       std::optional<RGB> customWeights = std::nullopt);

struct Titration {
    double acidM, acidMl, baseM, stepMl;
    double equivalence() const;
    double pH(double addedMl) const;
    std::vector<Point> run() const;
};
std::vector<Point> spectrum(double concentration, double pathCm, double peakNm, double epsilon);
} // namespace chem
