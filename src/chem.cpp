#include "chem.h"

#include <algorithm>
#include <cmath>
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
