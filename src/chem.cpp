#include "chem.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>

namespace chem {
namespace {
void require(bool ok, const char* message) {
    if (!ok)
        throw std::invalid_argument(message);
}
bool positive(double v) {
    return std::isfinite(v) && v > 0;
}
std::string fmtNum(double v, int prec = 4) {
    if (!std::isfinite(v))
        return "—";
    std::ostringstream oss;
    oss << std::setprecision(prec) << v;
    return oss.str();
}
std::string fmtFixed(double v, int decimals = 2) {
    if (!std::isfinite(v))
        return "—";
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(decimals) << v;
    return oss.str();
}
std::string joinZh(const std::vector<std::string>& items, const std::string& sep = "；") {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0)
            out += sep;
        out += items[i];
    }
    return out;
}

double computeSignal(const RGB& blank, const RGB& sample, const RGB& weights, bool isAbsorbance) {
    if (isAbsorbance)
        return absorbance(blank, sample, weights);
    double s = 0.0;
    for (int i = 0; i < 3; ++i) {
        require(sample[i] >= 0 && sample[i] <= 255 && std::isfinite(weights[i]), "无效 RGB 或权重。");
        s += weights[i] * sample[i];
    }
    require(std::isfinite(s), "加权信号超出数值范围。");
    return s;
}

struct FitEval {
    bool ok = false;
    Line line{};
    double trainRmse = std::numeric_limits<double>::infinity();
    std::vector<Point> points;
    std::vector<double> residuals;
    std::string rejectReasonZh;
};

FitEval fitSubset(const RGB& blank, const std::vector<const ColorSample*>& subset, const RGB& weights,
                  bool isAbsorbance) {
    FitEval out;
    try {
        out.points.reserve(subset.size());
        for (const auto* s : subset) {
            const double y = computeSignal(blank, s->stats.mean, weights, isAbsorbance);
            out.points.push_back({s->concentration, y});
        }
        out.line = fit(out.points);
        if (isAbsorbance && out.line.m <= 0) {
            out.rejectReasonZh = "表观吸光度未随浓度上升";
            return out;
        }
        double sqErr = 0.0;
        int nNonZero = 0;
        out.residuals.reserve(out.points.size());
        for (const auto& pt : out.points) {
            out.residuals.push_back(pt.y - out.line.evaluate(pt.x));
            if (pt.x > 0) {
                const double pred = out.line.inverse(pt.y);
                const double diff = pred - pt.x;
                sqErr += diff * diff;
                ++nNonZero;
            }
        }
        out.trainRmse = nNonZero > 0 ? std::sqrt(sqErr / nNonZero) : 0.0;
        out.ok = std::isfinite(out.trainRmse);
    } catch (const std::exception& e) {
        out.rejectReasonZh = e.what();
    }
    return out;
}

bool optimizeWeights(const RGB& blank, const std::vector<const ColorSample*>& subset, bool isAbsorbance,
                     RGB& bestWeights) {
    bool found = false;
    double bestScore = std::numeric_limits<double>::infinity();
    RGB best{0, 0, 1};

    auto tryWeight = [&](double wr, double wg, double wb) {
        const double norm = std::abs(wr) + std::abs(wg) + std::abs(wb);
        if (norm < 1e-9)
            return;
        RGB w{wr / norm, wg / norm, wb / norm};
        auto ev = fitSubset(blank, subset, w, isAbsorbance);
        if (!ev.ok)
            return;
        // Prefer lower concentration RMSE, tie-break with higher R^2
        const double score = ev.trainRmse + 1e-4 * (1.0 - ev.line.r2);
        if (score < bestScore) {
            bestScore = score;
            best = w;
            found = true;
        }
    };

    // Coarse simplex search (step = 0.1, non-negative weights for physical stability)
    for (int ir = 0; ir <= 10; ++ir) {
        for (int ig = 0; ig <= 10 - ir; ++ig) {
            const int ib = 10 - ir - ig;
            tryWeight(ir * 0.1, ig * 0.1, ib * 0.1);
        }
    }
    if (!found)
        return false;

    // Fine local refinement around best (step = 0.02)
    const RGB center = best;
    for (int dr = -4; dr <= 4; ++dr) {
        for (int dg = -4; dg <= 4; ++dg) {
            const double wr = center[0] + dr * 0.02;
            const double wg = center[1] + dg * 0.02;
            const double wb = 1.0 - wr - wg;
            if (wr >= 0.0 && wg >= 0.0 && wb >= 0.0)
                tryWeight(wr, wg, wb);
        }
    }
    bestWeights = best;
    return true;
}

std::string modelIdOf(ColorModelKind kind) {
    switch (kind) {
    case ColorModelKind::LogR:
        return "log_r";
    case ColorModelKind::LogG:
        return "log_g";
    case ColorModelKind::LogB:
        return "log_b";
    case ColorModelKind::LogWeightedRGB:
        return "log_weighted_rgb";
    case ColorModelKind::DirectR:
        return "direct_r";
    case ColorModelKind::DirectG:
        return "direct_g";
    case ColorModelKind::DirectB:
        return "direct_b";
    case ColorModelKind::DirectWeightedRGB:
        return "direct_weighted_rgb";
    case ColorModelKind::Auto:
        return "auto";
    }
    return "log_b";
}

std::string modelNameZhOf(ColorModelKind kind) {
    switch (kind) {
    case ColorModelKind::LogR:
        return "红通道表观吸光度 (Log-R)";
    case ColorModelKind::LogG:
        return "绿通道表观吸光度 (Log-G)";
    case ColorModelKind::LogB:
        return "蓝通道表观吸光度 (Log-B)";
    case ColorModelKind::LogWeightedRGB:
        return "优化加权 RGB 表观吸光度";
    case ColorModelKind::DirectR:
        return "红通道直接比色 (R)";
    case ColorModelKind::DirectG:
        return "绿通道直接比色 (G)";
    case ColorModelKind::DirectB:
        return "蓝通道直接比色 (B)";
    case ColorModelKind::DirectWeightedRGB:
        return "优化加权 RGB 直接比色";
    case ColorModelKind::Auto:
        return "自动优选模型";
    }
    return "蓝通道表观吸光度 (Log-B)";
}

bool isAbsorbanceKind(ColorModelKind kind) {
    return kind == ColorModelKind::LogR || kind == ColorModelKind::LogG || kind == ColorModelKind::LogB ||
           kind == ColorModelKind::LogWeightedRGB;
}

bool isWeightedKind(ColorModelKind kind) {
    return kind == ColorModelKind::LogWeightedRGB || kind == ColorModelKind::DirectWeightedRGB;
}

RGB fixedWeightsOf(ColorModelKind kind) {
    switch (kind) {
    case ColorModelKind::LogR:
    case ColorModelKind::DirectR:
        return {1.0, 0.0, 0.0};
    case ColorModelKind::LogG:
    case ColorModelKind::DirectG:
        return {0.0, 1.0, 0.0};
    default:
        return {0.0, 0.0, 1.0};
    }
}

std::string buildFormulaZh(const Line& line, bool isAbsorbance) {
    const std::string lhs = isAbsorbance ? "A" : "S";
    const std::string sign = line.b < 0 ? " − " : " + ";
    return lhs + " = " + fmtNum(line.m, 5) + " · C" + sign + fmtNum(std::abs(line.b), 5);
}
} // namespace

Line fit(const std::vector<Point>& points) {
    require(points.size() >= 3, "至少需要三个校准点（含空白）。");
    double x = 0, y = 0, lo = points.front().x, hi = lo;
    for (auto p : points) {
        require(std::isfinite(p.x) && std::isfinite(p.y), "校准数据必须是有限值。");
        x += p.x;
        y += p.y;
        lo = std::min(lo, p.x);
        hi = std::max(hi, p.x);
    }
    x /= points.size();
    y /= points.size();
    double xx = 0, yy = 0, xy = 0;
    bool interior = false;
    for (auto p : points) {
        xx += (p.x - x) * (p.x - x);
        yy += (p.y - y) * (p.y - y);
        xy += (p.x - x) * (p.y - y);
        interior |= p.x > lo && p.x < hi;
    }
    require(interior && positive(xx), "至少要有三个不同浓度。");
    require(positive(yy) && std::isfinite(xy) && std::abs(xy) > 1e-12 * std::sqrt(xx * yy),
            "响应没有可用的线性变化，请检查色块和权重。");
    const double slope = xy / xx;
    require(std::isfinite(slope) && std::isfinite(y - slope * x), "回归超出数值范围。");
    return {slope, y - slope * x, std::clamp(xy * xy / (xx * yy), 0.0, 1.0), lo, hi};
}

double Line::inverse(double response) const {
    require(std::isfinite(response) && std::isfinite(m) && m != 0, "无法反算。");
    const double v = (response - b) / m;
    require(std::isfinite(v), "反算超出数值范围。");
    return v;
}

double absorbance(const RGB& blank, const RGB& sample, const RGB& weights) {
    double reference = 0, intensity = 0;
    for (int i = 0; i < 3; ++i) {
        require(blank[i] >= 0 && blank[i] <= 255 && sample[i] >= 0 && sample[i] <= 255 &&
                    std::isfinite(weights[i]),
                "无效 RGB 或权重。");
        reference += weights[i] * blank[i];
        intensity += weights[i] * sample[i];
    }
    require(positive(reference) && positive(intensity), "组合信号必须为正，请检查空白与权重。");
    return std::log10(reference) - std::log10(intensity);
}

Decision screen(double estimate, double threshold, double margin, double low, double high, bool qc) {
    if (!qc)
        return Decision::Repeat;
    require(std::isfinite(estimate) && std::isfinite(threshold) && std::isfinite(margin) &&
                std::isfinite(low) && std::isfinite(high) && low < high && margin >= 0,
            "分流参数无效。");
    if (threshold - margin < low || threshold + margin > high)
        return Decision::Insufficient;
    if (estimate < low || estimate > high)
        return Decision::Confirm;
    if (estimate < threshold - margin)
        return Decision::Low;
    if (estimate > threshold + margin)
        return Decision::High;
    return Decision::Confirm;
}

QcReport evaluateRegionQc(const RegionStats& stats, bool isBlank) {
    QcReport report;
    report.passed = true;
    report.usableForCalibration = true;

    if (stats.pixelCount > 0 && stats.pixelCount < 9) {
        report.passed = false;
        report.warnings.push_back("框选面积过小，请至少框选 3×3 像素");
    }
    if (stats.glareRatio > 0.05) {
        report.passed = false;
        report.warnings.push_back("反光过曝，请避开强光重拍");
    }
    if (stats.darkRatio > 0.15) {
        report.passed = false;
        report.warnings.push_back("画面偏暗欠曝，请在均匀光线下重拍");
    }
    if (stats.clippedRatio > 0.05 && stats.glareRatio <= 0.05 && stats.darkRatio <= 0.15) {
        report.passed = false;
        report.warnings.push_back("像素通道饱和或触底，请调整拍摄曝光");
    }
    if (stats.effectiveRatio < 0.70) {
        report.passed = false;
        report.warnings.push_back("有效像素比例偏低，请避开边缘或反光区");
    }
    const double maxStd = std::max({stats.stddev[0], stats.stddev[1], stats.stddev[2]});
    if (maxStd > 28.0) {
        report.passed = false;
        report.warnings.push_back("色块内颜色波动过大（可能有气泡或跨边界），请重新框选纯液区");
    } else if (maxStd > 16.0) {
        report.warnings.push_back("色块内略不均匀，建议微调框选避开容器边缘");
    }
    if (isBlank && stats.mean[0] < 30.0 && stats.mean[1] < 30.0 && stats.mean[2] < 30.0) {
        report.passed = false;
        report.warnings.push_back("空白对照过暗，请检查是否误框背景或遮挡");
    }

    report.usableForCalibration = report.passed;
    if (report.warnings.empty()) {
        report.summaryZh = "质控通过";
    } else {
        report.summaryZh = joinZh(report.warnings);
    }
    return report;
}

std::string decisionLabelZh(Decision d, bool outOfRange) {
    if (d == Decision::Confirm && outOfRange)
        return "超出校准范围（建议稀释或精密复测）";
    switch (d) {
    case Decision::Low:
        return "明显低于阈值（初筛通过）";
    case Decision::High:
        return "高于阈值（需精密确认）";
    case Decision::Confirm:
        return "临界区（建议精密复测）";
    case Decision::Insufficient:
        return "校准范围未覆盖阈值（请补充标准液）";
    case Decision::Repeat:
        return "照片质控不通过（请重拍）";
    }
    return "照片质控不通过（请重拍）";
}

ColorModelResult selectBestColorModel(const std::vector<ColorSample>& standards) {
    ColorModelResult result;
    const ColorSample* blank = nullptr;
    int blankCount = 0;
    std::vector<const ColorSample*> usable;
    std::set<double> distinctConcs;

    for (const auto& s : standards) {
        if (s.concentration < 0)
            continue;
        const QcReport qc = s.qc.summaryZh.empty() && s.stats.pixelCount > 0
                                ? evaluateRegionQc(s.stats, s.concentration == 0)
                                : s.qc;
        if (s.concentration == 0) {
            ++blankCount;
            blank = &s;
            if (!qc.usableForCalibration) {
                result.errorZh = "空白对照质控不通过：" + qc.summaryZh;
                return result;
            }
            usable.push_back(&s);
            distinctConcs.insert(0.0);
        } else {
            if (!qc.usableForCalibration) {
                result.errorZh =
                    "标准液 " + (s.label.empty() ? fmtNum(s.concentration) : s.label) + " 质控不通过：" + qc.summaryZh;
                return result;
            }
            usable.push_back(&s);
            distinctConcs.insert(s.concentration);
        }
    }

    if (blankCount == 0 || !blank) {
        result.errorZh = "缺少空白对照（0 浓度），请先框选一个空白区域。";
        return result;
    }
    if (blankCount > 1) {
        result.errorZh = "检测到多个空白区域，请只保留一个有效空白。";
        return result;
    }
    if (distinctConcs.size() < 3) {
        result.errorZh = "有效标准液不足：至少需要 1 个空白和 2 档不同浓度的标准液。";
        return result;
    }

    const bool canLoocv = distinctConcs.size() >= 4;
    const std::vector<ColorModelKind> order = {
        ColorModelKind::LogB,           ColorModelKind::LogG,           ColorModelKind::LogR,
        ColorModelKind::LogWeightedRGB, ColorModelKind::DirectB,        ColorModelKind::DirectG,
        ColorModelKind::DirectR,        ColorModelKind::DirectWeightedRGB};

    int bestIdx = -1;
    double bestMetric = std::numeric_limits<double>::infinity();
    FitEval bestEval;

    for (auto kind : order) {
        ModelCandidate cand;
        cand.kind = kind;
        cand.id = modelIdOf(kind);
        cand.nameZh = modelNameZhOf(kind);
        cand.isAbsorbance = isAbsorbanceKind(kind);

        if (isWeightedKind(kind) && !canLoocv) {
            cand.valid = false;
            cand.loocvRmse = std::numeric_limits<double>::quiet_NaN();
            cand.rejectReasonZh = "标准点较少（仅 3 档），为防止过拟合已跳过多通道加权模型";
            result.candidates.push_back(cand);
            continue;
        }

        RGB w = fixedWeightsOf(kind);
        if (isWeightedKind(kind)) {
            if (!optimizeWeights(blank->stats.mean, usable, cand.isAbsorbance, w)) {
                cand.valid = false;
                cand.loocvRmse = std::numeric_limits<double>::quiet_NaN();
                cand.rejectReasonZh = "无法在当前标准液上找到稳定的正响应权重组合";
                result.candidates.push_back(cand);
                continue;
            }
        }
        cand.weights = w;

        FitEval full = fitSubset(blank->stats.mean, usable, w, cand.isAbsorbance);
        if (!full.ok) {
            cand.valid = false;
            cand.loocvRmse = std::numeric_limits<double>::quiet_NaN();
            cand.rejectReasonZh = full.rejectReasonZh.empty() ? "线性拟合无效" : full.rejectReasonZh;
            result.candidates.push_back(cand);
            continue;
        }

        cand.r2 = full.line.r2;
        cand.trainRmse = full.trainRmse;

        if (canLoocv) {
            double sqErr = 0.0;
            int cvCount = 0;
            bool cvOk = true;
            for (size_t i = 0; i < usable.size(); ++i) {
                if (usable[i]->concentration <= 0)
                    continue; // always keep blank as reference
                std::vector<const ColorSample*> fold;
                fold.reserve(usable.size() - 1);
                std::set<double> foldConcs;
                for (size_t j = 0; j < usable.size(); ++j) {
                    if (j == i)
                        continue;
                    fold.push_back(usable[j]);
                    foldConcs.insert(usable[j]->concentration);
                }
                if (foldConcs.size() < 3) {
                    cvOk = false;
                    break;
                }
                RGB foldW = w;
                if (isWeightedKind(kind)) {
                    if (!optimizeWeights(blank->stats.mean, fold, cand.isAbsorbance, foldW)) {
                        cvOk = false;
                        break;
                    }
                }
                FitEval foldFit = fitSubset(blank->stats.mean, fold, foldW, cand.isAbsorbance);
                if (!foldFit.ok) {
                    cvOk = false;
                    break;
                }
                try {
                    const double sig =
                        computeSignal(blank->stats.mean, usable[i]->stats.mean, foldW, cand.isAbsorbance);
                    const double pred = foldFit.line.inverse(sig);
                    const double err = pred - usable[i]->concentration;
                    sqErr += err * err;
                    ++cvCount;
                } catch (const std::exception&) {
                    cvOk = false;
                    break;
                }
            }
            if (!cvOk || cvCount == 0) {
                cand.valid = false;
                cand.loocvRmse = std::numeric_limits<double>::quiet_NaN();
                cand.rejectReasonZh = "留一交叉验证不稳定（可能存在共线或异常标准点）";
                result.candidates.push_back(cand);
                continue;
            }
            cand.loocvRmse = std::sqrt(sqErr / cvCount);
        } else {
            cand.loocvRmse = std::numeric_limits<double>::quiet_NaN();
        }

        cand.valid = true;
        // Include 8-bit camera quantization sensitivity floor (0.5 grey-level equivalent in concentration units)
        // so low-sensitivity channels with tiny dynamic range cannot win on noiseless floating-point ties.
        double midIntensity = 0.0;
        for (const auto* s : usable) {
            midIntensity += w[0] * s->stats.mean[0] + w[1] * s->stats.mean[1] + w[2] * s->stats.mean[2];
        }
        midIntensity = std::max(10.0, midIntensity / std::max<size_t>(1, usable.size()));
        const double sigQuant = cand.isAbsorbance ? (0.5 / (midIntensity * std::log(10.0))) : 0.5;
        const double concQuant = sigQuant / std::max(1e-9, std::abs(full.line.m));

        // Parsimony factor: prefer simpler single-channel absorbance baseline when errors are nearly tied
        double parsimony = 1.0;
        if (isWeightedKind(kind))
            parsimony *= 1.03;
        if (!cand.isAbsorbance)
            parsimony *= 1.02;

        const double baseErr = canLoocv ? cand.loocvRmse : cand.trainRmse;
        const double effErr = std::hypot(baseErr, concQuant);
        const double metric = effErr * parsimony + 1e-4 * (1.0 - cand.r2);

        const int idx = static_cast<int>(result.candidates.size());
        result.candidates.push_back(cand);
        if (metric < bestMetric) {
            bestMetric = metric;
            bestIdx = idx;
            bestEval = std::move(full);
        }
    }

    if (bestIdx < 0) {
        result.errorZh = "所有候选比色模型均未通过检验，请检查标准液浓度梯度、空白或拍摄光照。";
        return result;
    }

    const auto& chosen = result.candidates[bestIdx];
    result.ok = true;
    result.kind = chosen.kind;
    result.id = chosen.id;
    result.nameZh = chosen.nameZh;
    result.weights = chosen.weights;
    result.isAbsorbance = chosen.isAbsorbance;
    result.line = bestEval.line;
    result.loocvRmse = chosen.loocvRmse;
    result.trainRmse = chosen.trainRmse;
    result.degraded = !canLoocv;
    result.points = std::move(bestEval.points);
    result.residuals = std::move(bestEval.residuals);
    result.formulaZh = buildFormulaZh(result.line, result.isAbsorbance);

    if (canLoocv) {
        result.reasonZh = "自动优选【" + result.nameZh + "】（留一交叉验证误差最小：RMSE = " +
                          fmtFixed(result.loocvRmse, 2) + "，R² = " + fmtFixed(result.line.r2, 4) + "）";
    } else {
        result.reasonZh = "标准点较少（仅 3 档），已自动降级选用【" + result.nameZh + "】（R² = " +
                          fmtFixed(result.line.r2, 4) + "，建议增至 4 档以上标准液以启用交叉验证）";
    }
    return result;
}

ColorAnalysisResult analyzeColorimetry(const std::vector<ColorSample>& samples, double threshold,
                                       double margin, ColorModelKind preferred,
                                       std::optional<RGB> customWeights) {
    ColorAnalysisResult out;
    std::vector<ColorSample> normalized = samples;
    const ColorSample* blank = nullptr;
    int blankCount = 0;
    double calLow = std::numeric_limits<double>::infinity();
    double calHigh = 0.0;

    for (size_t i = 0; i < normalized.size(); ++i) {
        auto& s = normalized[i];
        if (s.qc.summaryZh.empty() && s.stats.pixelCount > 0)
            s.qc = evaluateRegionQc(s.stats, s.concentration == 0);
        if (s.label.empty()) {
            if (s.concentration == 0)
                s.label = "空白";
            else if (s.concentration > 0)
                s.label = "S" + std::to_string(i + 1);
            else
                s.label = "X" + std::to_string(i + 1);
        }
        if (s.concentration == 0) {
            ++blankCount;
            blank = &s;
        } else if (s.concentration > 0) {
            calLow = std::min(calLow, s.concentration);
            calHigh = std::max(calHigh, s.concentration);
        }
    }

    if (blankCount == 0 || !blank) {
        out.errorZh = "缺少空白对照（0 浓度），请先框选空白区域。";
        out.calibrationQc.passed = false;
        out.calibrationQc.usableForCalibration = false;
        out.calibrationQc.summaryZh = out.errorZh;
        return out;
    }
    if (blankCount > 1) {
        out.errorZh = "检测到多个空白区域，请只保留一个有效空白。";
        out.calibrationQc.passed = false;
        out.calibrationQc.usableForCalibration = false;
        out.calibrationQc.summaryZh = out.errorZh;
        return out;
    }

    if (preferred == ColorModelKind::Auto) {
        out.model = selectBestColorModel(normalized);
    } else {
        // Fit the explicitly requested model
        std::vector<const ColorSample*> usable;
        for (const auto& s : normalized) {
            if (s.concentration < 0)
                continue;
            if (!s.qc.usableForCalibration) {
                out.errorZh = (s.concentration == 0 ? "空白对照" : ("标准液 " + s.label)) +
                              " 质控不通过：" + s.qc.summaryZh;
                out.calibrationQc.passed = false;
                out.calibrationQc.usableForCalibration = false;
                out.calibrationQc.summaryZh = out.errorZh;
                return out;
            }
            usable.push_back(&s);
        }
        const bool isAbs = isAbsorbanceKind(preferred);
        RGB w = customWeights.value_or(fixedWeightsOf(preferred));
        if (!customWeights.has_value() && isWeightedKind(preferred)) {
            if (!optimizeWeights(blank->stats.mean, usable, isAbs, w)) {
                out.errorZh = "无法自动确定稳定的 RGB 权重，请检查标准液或改用单通道。";
                return out;
            }
        }
        FitEval ev = fitSubset(blank->stats.mean, usable, w, isAbs);
        if (!ev.ok) {
            out.errorZh = ev.rejectReasonZh.empty() ? "所选模型拟合失败。" : ev.rejectReasonZh;
            return out;
        }
        out.model.ok = true;
        out.model.kind = preferred;
        out.model.id = modelIdOf(preferred);
        out.model.nameZh = modelNameZhOf(preferred);
        out.model.weights = w;
        out.model.isAbsorbance = isAbs;
        out.model.line = ev.line;
        out.model.trainRmse = ev.trainRmse;
        out.model.loocvRmse = std::numeric_limits<double>::quiet_NaN();
        out.model.points = std::move(ev.points);
        out.model.residuals = std::move(ev.residuals);
        out.model.formulaZh = buildFormulaZh(ev.line, isAbs);
        out.model.reasonZh = "手动指定【" + out.model.nameZh + "】（R² = " + fmtFixed(ev.line.r2, 4) + "）";
    }

    if (!out.model.ok) {
        out.errorZh = out.model.errorZh;
        out.calibrationQc.passed = false;
        out.calibrationQc.usableForCalibration = false;
        out.calibrationQc.summaryZh = out.errorZh;
        return out;
    }

    out.calibrationQc.passed = true;
    out.calibrationQc.usableForCalibration = true;
    out.calibrationQc.summaryZh = "校准质控通过";
    out.calLow = std::isfinite(calLow) ? calLow : out.model.line.low;
    out.calHigh = calHigh > 0 ? calHigh : out.model.line.high;

    int passLowCount = 0;
    for (int i = 0; i < static_cast<int>(normalized.size()); ++i) {
        const auto& s = normalized[i];
        SampleAnalysis sa;
        sa.index = i;
        sa.label = s.label;
        sa.concentration = s.concentration;
        sa.qc = s.qc;

        if (s.concentration >= 0) {
            try {
                sa.signal =
                    computeSignal(blank->stats.mean, s.stats.mean, out.model.weights, out.model.isAbsorbance);
            } catch (const std::exception&) {
                sa.signal = std::numeric_limits<double>::quiet_NaN();
            }
            sa.verdictZh = s.concentration == 0 ? "空白对照" : "校准标准点";
            sa.decision = Decision::Low;
        } else {
            ++out.unknownCount;
            if (!s.qc.passed) {
                sa.decision = Decision::Repeat;
                sa.verdictZh = "照片质控不通过（请重拍）";
                if (!s.qc.summaryZh.empty() && s.qc.summaryZh != "质控通过")
                    sa.verdictZh += " · " + s.qc.summaryZh;
                ++out.repeatCount;
            } else {
                try {
                    sa.signal = computeSignal(blank->stats.mean, s.stats.mean, out.model.weights,
                                              out.model.isAbsorbance);
                    const double est = out.model.line.inverse(sa.signal);
                    sa.hasEstimate = true;
                    sa.estimate = est;
                    sa.outOfRange = (est < out.calLow || est > out.calHigh);
                    sa.decision =
                        screen(est, threshold, margin, out.calLow, out.calHigh, true);
                    sa.verdictZh = decisionLabelZh(sa.decision, sa.outOfRange);
                    if (sa.decision == Decision::Low)
                        ++passLowCount;
                    if (sa.decision == Decision::Confirm || sa.decision == Decision::High || sa.outOfRange) {
                        sa.needsPrecisionConfirm = true;
                        ++out.confirmCount;
                    }
                } catch (const std::exception&) {
                    sa.decision = Decision::Repeat;
                    sa.verdictZh = "照片质控不通过（请重拍）";
                    ++out.repeatCount;
                }
            }
        }
        out.samples.push_back(std::move(sa));
    }

    out.ok = true;
    std::ostringstream sum;
    sum << "已采用【" << out.model.nameZh << "】（R² = " << fmtFixed(out.model.line.r2, 4);
    if (std::isfinite(out.model.loocvRmse))
        sum << "，交叉验证误差 " << fmtFixed(out.model.loocvRmse, 2);
    sum << "）。";
    if (out.unknownCount == 0) {
        sum << "校准完成，请框选未知样以获取初筛结论。";
    } else {
        sum << "共 " << out.unknownCount << " 个未知样：" << passLowCount << " 个初筛通过，"
            << out.confirmCount << " 个建议精密复测/确认";
        if (out.repeatCount > 0)
            sum << "，" << out.repeatCount << " 个需重拍";
        sum << "。";
    }
    out.summaryZh = sum.str();
    return out;
}

double Titration::equivalence() const {
    require(positive(acidM) && positive(baseM) && positive(acidMl), "浓度与初始体积必须为正。");
    const double v = acidM * acidMl / baseM;
    require(positive(v), "等当体积超出数值范围。");
    return v;
}
double Titration::pH(double addedMl) const {
    equivalence();
    require(std::isfinite(addedMl) && addedMl >= 0, "加液体积无效。");
    constexpr double kw = 1e-14; // ideal dilute solution, 25 degrees Celsius
    const double d = (acidM * acidMl - baseM * addedMl) / (acidMl + addedMl);
    const double q = std::hypot(d, 2 * std::sqrt(kw));
    const double h = d >= 0 ? (d + q) / 2 : 2 * kw / (q - d);
    return -std::log10(h);
}
std::vector<Point> Titration::run() const {
    const double end = 1.5 * equivalence();
    require(positive(stepMl) && end / stepMl >= 3 && end / stepMl <= 50000,
            "请调节步长，使曲线包含 3 至 50,000 个加液步。");
    std::vector<Point> points;
    for (int i = 0; i * stepMl < end; ++i)
        points.push_back({i * stepMl, pH(i * stepMl)});
    points.push_back({end, pH(end)});
    return points;
}
std::vector<Point> spectrum(double concentration, double pathCm, double peakNm, double epsilon) {
    require(concentration >= 0 && std::isfinite(concentration) && positive(pathCm) && positive(epsilon) &&
                peakNm >= 390 && peakNm <= 790,
            "光谱参数超限。");
    // Illustrative Gaussian absorption band, sigma = 25 nm. Concentration is in micromol/L.
    std::vector<Point> out;
    for (int nm = 350; nm <= 830; ++nm) {
        const double z = (nm - peakNm) / 25;
        const double a = epsilon * pathCm * concentration * 1e-6 * std::exp(-0.5 * z * z);
        require(std::isfinite(a), "吸光度超出数值范围。");
        out.push_back({double(nm), a});
    }
    return out;
}
} // namespace chem
