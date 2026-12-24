#ifndef SLIDERRAMP_H
#define SLIDERRAMP_H

#include <algorithm>
#include <cmath>

/*
    A slider over numbers that run from small to large, such as a length in photo pixels:
    each step is the same share of the number, not the same amount, so 10 and 5000 are
    both easy to set. SliderEditor's logarithmic modes (UR_LogScale, UR_ExactValue).
*/
struct SliderRamp
{
    static constexpr int kSteps = 1000;

    SliderRamp() = default;
    /* 0 < least < most */
    SliderRamp(double least, double most) : lo(std::log(least)), hi(std::log(most)) {}

    double at(int pos) const
    {
        return std::exp(lo + double(pos) / kSteps * (hi - lo));
    }
    /* The nearest there is: an end, for a number past it. */
    int posOf(double v) const
    {
        if (!(v > 0.0)) return 0;
        const double f = (std::log(v) - lo) / (hi - lo);
        return int(std::clamp(f, 0.0, 1.0) * kSteps + 0.5);
    }
    bool operator==(const SliderRamp &) const = default;

    /* What a drag gives: three figures, and no more than so many decimals. 1238 is 1240,
       and 8.237 is 8.2. */
    static double tidy(double v, int decimals)
    {
        if (!(v > 0.0)) return 0.0;
        const double figures = std::pow(10.0, std::floor(std::log10(v)) - 2.0);
        const double unit = std::max(figures, std::pow(10.0, -decimals));
        return std::round(v / unit) * unit;
    }

private:
    double lo = 0.0, hi = 1.0;
};

#endif // SLIDERRAMP_H
