// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <vector>

namespace FrameMetrics {
// Preserve session totals, but bound the work for each percentile report.
constexpr std::size_t window = 240;
struct Samples {
    std::deque<double> recent;
    std::uint64_t count = 0;
    double sum = 0;

    void add(double value) {
        if (recent.size() == window) recent.pop_front();
        recent.push_back(value);
        ++count;
        sum += value;
    }
    double mean() const { return count ? sum / count : 0; }
    std::vector<double> values() const { return {recent.begin(), recent.end()}; }
};

struct Clock {
    std::uint64_t count = 0;
    double first = 0, last = 0;
    void add(double time) {
        if (count == 0 || time < first) first = time;
        last = std::max(last, time);
        ++count;
    }
    double hz() const { return last > first ? (count - 1) / (last - first) : 0; }
};

struct Presentations {
    Clock session;
    std::deque<double> recent;
    void add(double time) {
        if (!(time > 0) || !std::isfinite(time)) return;
        // Metal can complete callbacks out of order. Keep unique timestamps
        // within the window and ignore stale callbacks after eviction.
        if (recent.size() == window && time <= recent.front()) return;
        if (recent.empty() || time > recent.back()) recent.push_back(time);
        else {
            auto pos = std::lower_bound(recent.begin(), recent.end(), time);
            if (*pos == time) return;
            recent.insert(pos, time);
        }
        if (recent.size() > window) recent.pop_front();
        session.add(time);
    }
    double recentHz() const {
        return recent.size() > 1 ? (recent.size()-1)/(recent.back()-recent.front()) : 0;
    }
    std::vector<double> intervals() const {
        std::vector<double> result;
        for (std::size_t i = 1; i < recent.size(); ++i)
            result.push_back((recent[i] - recent[i-1]) * 1000);
        return result;
    }
};
}
