#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace smooth_pvt {

// A zero-acceleration to zero-acceleration speed transition. Short ramps
// are triangular in acceleration; longer ones reach the acceleration limit.
struct Ramp {
    double rise, hold;
    double duration() const { return 2 * rise + hold; }
};

inline Ramp ramp(double dv, double accel, double jerk)
{
    const double rise = std::min(accel / jerk, std::sqrt(std::abs(dv) / jerk));
    return {rise, std::max(0., std::abs(dv) / accel - rise)};
}

inline double transition(double u, double v, double a, double j)
{
    return (u + v) * 0.5 * ramp(v - u, a, j).duration();
}

struct State {
    double s = 0, v = 0, a = 0;
    void advance(double dt, double j)
    {
        s += dt * (v + dt * (a * 0.5 + dt * j / 6));
        v += dt * (a + 0.5 * dt * j);
        a += dt * j;
    }
};

struct Profile {
    double initial, duration = 0;
    std::array<double, 7> times{}, jerks{};

    Profile(double length, double u, double v, double limit, double acc, double dec, double jerk)
        : initial(u)
    {
        auto required = [&](double top) {
            return transition(u, top, acc, jerk) + transition(top, v, dec, jerk);
        };
        double top = limit;
        if (required(top) > length) {
            double lo = std::max(u, v), hi = limit;
            for (int i = 0; i < 60; ++i) {
                double mid = (lo + hi) * 0.5;
                if (required(mid) <= length) lo = mid;
                else hi = mid;
            }
            top = lo;
        }
        const Ramp up = ramp(top-u,acc,jerk), down = ramp(top-v,dec,jerk);
        times = {up.rise,up.hold,up.rise,std::max(0.,length-required(top))/top,
                 down.rise,down.hold,down.rise};
        jerks = {jerk,0,-jerk,0,-jerk,0,jerk};
        for (double dt : times) duration += dt;
    }

    State at(double t) const
    {
        State state{0,initial,0};
        for (size_t i=0; i<times.size() && t>0; ++i) {
            const double dt = std::min(times[i],t);
            state.advance(dt,jerks[i]);
            t -= dt;
        }
        return state;
    }
};
}
