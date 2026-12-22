#include "chem.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace chem;

namespace {
ColorSample makeCleanSample(const std::string& label, double conc, RGB rgb) {
    ColorSample s;
    s.label = label;
    s.concentration = conc;
    s.stats.mean = rgb;
    s.stats.median = rgb;
    s.stats.stddev = {2.0, 2.0, 2.0};
    s.stats.effectiveRatio = 0.98;
    s.stats.glareRatio = 0.0;
    s.stats.darkRatio = 0.0;
    s.stats.clippedRatio = 0.0;
    s.stats.pixelCount = 400;
    s.qc = evaluateRegionQc(s.stats, conc == 0.0);
    return s;
}
} // namespace

int main() {
    int failed = 0, total = 0;
    auto check = [&](bool ok, const char* name) {
        ++total;
        if (!ok) {
            std::cerr << name << " failed\n";
            ++failed;
        }
    };
    auto throws = [](auto fn) {
        try {
            fn();
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };

    // Existing core chemistry & screening tests
    const Line l = fit({{0, 1}, {10, 3}, {20, 5}});
    check(std::abs(l.m - .2) < 1e-12 && l.b == 1 && l.r2 == 1, "fit");
    check(std::abs(l.inverse(4) - 15) < 1e-12, "inverse");
    check(throws([] { fit({{0, 1}, {0, 1}, {1, 2}}); }), "duplicate levels");
    check(throws([] { fit({{0, 1}, {1, 1}, {2, 1}}); }), "no response");
    check(throws([] { fit({{0, 1}, {1, NAN}, {2, 2}}); }), "not finite");
    check(std::abs(absorbance({120, 200, 200}, {120, 100, 100}, {0, 1, 2}) - std::log10(2)) < 1e-12,
          "mixed signal");
    check(throws([] { absorbance({10, 2, 3}, {0, 4, 6}, {1, 0, 0}); }), "zero intensity");
    check(screen(10, 25, 5, 10, 40, true) == Decision::Low, "low");
    check(screen(20, 25, 5, 10, 40, true) == Decision::Confirm, "lower edge");
    check(screen(30, 25, 5, 10, 40, true) == Decision::Confirm, "upper edge");
    check(screen(38, 25, 5, 10, 40, true) == Decision::High, "high");
    check(screen(11, 9, 3, 10, 40, true) == Decision::Insufficient, "low standards");
    check(screen(11, 25, 3, 10, 40, false) == Decision::Repeat, "quality");
    check(screen(1, 25, 3, 10, 40, true) == Decision::Confirm, "no extrapolation");
    Titration acid{.1, 10, .1, .05};
    check(std::abs(acid.pH(0) - 1) < 1e-9, "acid");
    check(std::abs(acid.pH(acid.equivalence()) - 7) < 1e-10, "neutrality");
    check(std::abs(acid.pH(15) - (14 + std::log10(.02))) < 1e-9, "excess base");
    auto data = acid.run();
    check(data.size() == 301 && data.back().x == 15, "volume steps");
    acid.stepMl = 0;
    check(throws([&] { acid.run(); }), "invalid step");
    auto a = spectrum(40, 1, 510, 10000), b = spectrum(80, 1, 510, 10000);
    check(a.size() == 481 && a.at(160).x == 510 && std::abs(a.at(160).y - .4) < 1e-12, "peak");
    check(a[150].y == a[170].y && a[150].y * 2 == b[150].y, "spectral shape");
    check(throws([] { spectrum(-1, 1, 400, 3); }), "negative concentration");

    // Smart Color QC tests
    {
        RegionStats clean{{200, 180, 150}, {200, 180, 150}, {3.0, 2.5, 2.0}, 0.99, 0.0, 0.0, 0.0, 400};
        auto qc = evaluateRegionQc(clean, false);
        check(qc.passed && qc.usableForCalibration && qc.summaryZh == "质控通过", "qc clean");

        RegionStats glare = clean;
        glare.glareRatio = 0.12;
        glare.clippedRatio = 0.12;
        auto qg = evaluateRegionQc(glare, false);
        check(!qg.passed && qg.summaryZh.find("反光过曝") != std::string::npos, "qc glare");

        RegionStats dark = clean;
        dark.darkRatio = 0.25;
        auto qd = evaluateRegionQc(dark, false);
        check(!qd.passed && qd.summaryZh.find("欠曝") != std::string::npos, "qc dark");

        RegionStats bubble = clean;
        bubble.stddev = {32.0, 10.0, 8.0};
        auto qb = evaluateRegionQc(bubble, false);
        check(!qb.passed && qb.summaryZh.find("波动过大") != std::string::npos, "qc bubble variance");

        RegionStats darkBlank = clean;
        darkBlank.mean = {15.0, 18.0, 12.0};
        auto qbl = evaluateRegionQc(darkBlank, true);
        check(!qbl.passed && qbl.summaryZh.find("空白") != std::string::npos, "qc dark blank");
    }

    // Smart Color Auto-Model Selection & LOOCV tests
    auto synthRgb = [](double c) -> RGB {
        return {236.0 - 0.15 * c, 226.0 * std::pow(10.0, -0.0052 * c), 222.0 * std::pow(10.0, -0.0125 * c)};
    };
    {
        std::vector<ColorSample> stds = {
            makeCleanSample("空白", 0.0, synthRgb(0.0)),
            makeCleanSample("S1", 10.0, synthRgb(10.0)),
            makeCleanSample("S2", 20.0, synthRgb(20.0)),
            makeCleanSample("S3", 30.0, synthRgb(30.0)),
            makeCleanSample("S4", 40.0, synthRgb(40.0)),
        };
        auto model = selectBestColorModel(stds);
        check(model.ok && !model.degraded, "auto model ok");
        check(model.isAbsorbance && model.line.r2 > 0.999 && model.loocvRmse < 0.2,
              "auto model selects accurate absorbance");
        check(model.residuals.size() == 5 && !model.candidates.empty(), "auto model residuals & candidates");

        // Degraded 3-point standards (blank + 2 standards)
        std::vector<ColorSample> few = {stds[0], stds[1], stds[4]};
        auto deg = selectBestColorModel(few);
        check(deg.ok && deg.degraded && std::isnan(deg.loocvRmse), "auto model graceful degradation");

        // Missing blank fails cleanly
        std::vector<ColorSample> noBlank = {stds[1], stds[2], stds[3], stds[4]};
        auto nb = selectBestColorModel(noBlank);
        check(!nb.ok && nb.errorZh.find("空白") != std::string::npos, "missing blank rejected");
    }

    // Full end-to-end colorimetry analysis & 2-stage screening verdicts
    {
        std::vector<ColorSample> all = {
            makeCleanSample("空白", 0.0, synthRgb(0.0)),
            makeCleanSample("S1", 10.0, synthRgb(10.0)),
            makeCleanSample("S2", 20.0, synthRgb(20.0)),
            makeCleanSample("S3", 30.0, synthRgb(30.0)),
            makeCleanSample("S4", 40.0, synthRgb(40.0)),
            makeCleanSample("X1", -1.0, synthRgb(12.5)), // Low
            makeCleanSample("X2", -1.0, synthRgb(26.0)), // Borderline Confirm
            makeCleanSample("X3", -1.0, synthRgb(35.0)), // High
            makeCleanSample("X4", -1.0, synthRgb(55.0)), // Out of range
        };
        // Add a glare-corrupted unknown X5
        ColorSample bad = makeCleanSample("X5", -1.0, synthRgb(15.0));
        bad.stats.glareRatio = 0.20;
        bad.stats.clippedRatio = 0.20;
        bad.qc = evaluateRegionQc(bad.stats, false);
        all.push_back(bad);

        auto res = analyzeColorimetry(all, 25.0, 3.0);
        check(res.ok && res.unknownCount == 5 && res.confirmCount == 3 && res.repeatCount == 1,
              "full analysis counts");
        check(res.samples[5].decision == Decision::Low &&
                  res.samples[5].verdictZh == "明显低于阈值（初筛通过）" &&
                  !res.samples[5].needsPrecisionConfirm,
              "verdict low");
        check(res.samples[6].decision == Decision::Confirm &&
                  res.samples[6].verdictZh == "临界区（建议精密复测）" &&
                  res.samples[6].needsPrecisionConfirm,
              "verdict confirm");
        check(res.samples[7].decision == Decision::High &&
                  res.samples[7].verdictZh == "高于阈值（需精密确认）" &&
                  res.samples[7].needsPrecisionConfirm,
              "verdict high");
        check(res.samples[8].outOfRange && res.samples[8].needsPrecisionConfirm &&
                  res.samples[8].verdictZh.find("超出校准范围") != std::string::npos,
              "verdict out of range");
        check(res.samples[9].decision == Decision::Repeat &&
                  res.samples[9].verdictZh.find("照片质控不通过（请重拍）") != std::string::npos,
              "verdict qc repeat");
    }

    std::cout << total - failed << "/" << total << " checks passed\n";
    return failed ? 1 : 0;
}
