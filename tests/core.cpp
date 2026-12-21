#include "chem.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace chem;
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
    std::cout << total - failed << "/" << total << " checks passed\n";
    return failed ? 1 : 0;
}
