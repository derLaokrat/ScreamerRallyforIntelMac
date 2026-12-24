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

// Pictures of a race that stayed on the screen too long, and why.
struct Hitches {
    struct Figures { double gap = 0, encode = 0, card = 0; };       // milliseconds: since the call before, to describe it, to draw it
    std::uint64_t pictures = 0, called = 0, described = 0, drawn = 0, other = 0;
    double longest = 0;
    std::deque<double> unready;                 // when one was not ready in time, lately

    void add(double interval, const Figures &f, double now, double refresh = 1000/60.) {
        ++pictures;
        if (interval < 1.5*refresh) return;
        longest = std::max(longest, interval);
        if (f.gap > 1.5*refresh) ++called;      // the system asked too late
        else if (f.card > .85*refresh) ++drawn;
        else if (f.encode > .5*refresh) ++described;
        else ++other;
        if (f.gap <= 1.5*refresh) unready.push_back(now);
        while (!unready.empty() && now-unready.front() > 10) unready.pop_front();
    }
    std::uint64_t late() const { return called+described+drawn+other; }
    bool often() const { return unready.size() >= 4; }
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
