// SPDX-License-Identifier: GPL-3.0-only
#include "../Sources/FrameMetrics.hpp"
#include <cassert>

int main() {
    FrameMetrics::Presentations frames;
    FrameMetrics::Samples samples;
    for (double invalid : {0., -1., std::nan(""), HUGE_VAL}) frames.add(invalid);
    assert(frames.session.count == 0 && frames.recentHz() == 0);
    frames.add(2); frames.add(1); frames.add(2); frames.add(3);
    assert(frames.session.count == 3 && frames.session.hz() == 1);
    assert(frames.intervals() == std::vector<double>({1000., 1000.}));
    frames = {};
    for (int n = 0; n < 216000; ++n) {
        frames.add(1. + n / 60.);
        samples.add(n);
    }
    frames.add(1); frames.add(frames.recent.back());
    assert(frames.session.count == 216000 && frames.session.hz() == 60);
    assert(frames.recent.size() == FrameMetrics::window);
    assert(samples.values().size() == FrameMetrics::window);
    assert(samples.mean() == 107999.5 && samples.recent.front() == 216000-FrameMetrics::window);
    for (int n = 0; n < 240; ++n) frames.add(3601. + n / 30.);
    assert(std::abs(frames.recentHz() - 30.) < 1e-6 && frames.session.hz() > 59);
}
