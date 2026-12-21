#pragma once
#include <array>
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

struct Titration {
    double acidM, acidMl, baseM, stepMl;
    double equivalence() const;
    double pH(double addedMl) const;
    std::vector<Point> run() const;
};
std::vector<Point> spectrum(double concentration, double pathCm, double peakNm, double epsilon);
} // namespace chem
