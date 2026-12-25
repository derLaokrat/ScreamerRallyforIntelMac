// The road: what a wheel stands on, where the road ends, which way it runs.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "math.hpp"

namespace rally {

/// How a surface drives, sounds and throws up dust.
struct RoadKind {
    float grip[3] = {};      // for each kind of tyre
    int32_t roughness = 0;   // 0 smooth ... 4 rocky, see bump_at
    int32_t dust = 0;        // bits 0-1: which cloud, bit 2: also without skidding
    int32_t dust_spread = 0;
    int32_t rolling_sound = 0;
    int32_t skid_sound = 0;
    int32_t reserved = 0;
};

struct Footing {
    float height;
    Vec3 normal;  // not normalised, points up
    int kind;
};

/// A point of the road's border. `angle` runs along it, the road lies on its inner side.
struct Border {
    float angle, x, z;
};

/// A point on the road's middle with the direction of travel there.
struct Way {
    float angle, x, z;
};

/// What the co-driver says about the next turn.
enum class Turn : int32_t { Left, Right, HardLeft, HardRight, BothWays };
struct Note {
    float x, z;
    Turn turn;
};

/// A camera beside the course.
struct Stand {
    enum Kind : int32_t { Fixed, Riding, Reaching, Circling, Ahead };
    float x, y, z, pitch, heading, roll;
    int32_t kind;
    float value;           // speed, nearness or distance, depending on the kind
};

/// One bend of the racing line.
struct Bend {
    float x0, z0, x1, z1;  // two control points
    float caution;         // 0 ... 100: how much slower than flat out a computer driver takes it
    float distance;        // along the line, from the start to the end of this bend
};

struct LinePoint {
    double x, z;
    double angle;          // direction of travel
};

/// The smooth line the course is measured along. One bend counts as one step of progress.
class Line {
 public:
    explicit Line(std::vector<Bend> bends = {}, Vec3 start = {}) : bends_(std::move(bends)), start_(start) {}
    Vec3 start() const { return start_; }
    int size() const { return int(bends_.size()); }
    LinePoint at(double progress) const;
    double distance(double progress) const;
    double length() const { return bends_.empty() ? 0 : bends_.back().distance; }
    float caution(double progress) const { return bends_[int(progress) % size()].caution; }

    /// The point about `way` further on.
    LinePoint ahead(double progress, double way) const;
    /// The progress of the point nearest to a place, looked for from the last known one on.
    /// `rounds` tells whether the start line was passed: 1 forwards, -1 backwards.
    double nearest(double progress, Vec3 place, int& rounds) const;

 private:
    struct Arc {
        double x[3], z[3];
        double t;
    };
    Arc arc(double progress) const;
    static LinePoint point(const Arc& arc);
    Vec3 mark(double progress) const;

    std::vector<Bend> bends_;
    Vec3 start_;  // where the cars line up
};

class Course {
 public:
    static std::unique_ptr<Course> load(const std::string& path);

    std::optional<Footing> footing(double x, double z) const;
    bool on_road(double x, double z) const;
    const Border* border(double x, double z) const;          // the nearest one, null far away
    std::optional<double> direction(double x, double z) const;

    const RoadKind& kind(int index) const { return kinds_[index]; }
    const Line& line() const { return line_; }
    const std::vector<Note>& notes() const { return notes_; }
    const std::vector<Stand>& stands() const { return stands_; }
    int track() const { return track_; }
    int best_pressure(int tyres) const { return best_pressure_[tyres]; }

 private:
    struct Triangle {
        float x[3], y[3], z[3];
        int32_t kind;
        int32_t piece;     // the piece of road it belongs to
        bool holds(double px, double pz) const;
    };
    struct Tile {
        uint32_t triangles, triangle_count, borders, border_count, ways, way_count;
    };
    static constexpr int kTiles = 256;
    static constexpr double kTileSize = 8192;
    static constexpr double kOrigin = 0x100000;

    const Tile* tile(int column, int row) const;
    const Triangle* triangle(double& x, double& z) const;
    template <class Point>
    const Point* nearest(const std::vector<Point>& points, uint32_t Tile::*first, uint32_t Tile::*count, double x,
                         double z) const;

    std::vector<RoadKind> kinds_;
    std::vector<Triangle> triangles_;
    std::vector<uint32_t> order_;  // the triangles of each tile, in the order they count
    std::vector<Border> borders_;
    std::vector<Way> ways_;
    std::vector<Tile> tiles_;
    std::vector<int32_t> grid_;    // tile index or -1
    Line line_;
    std::vector<Note> notes_;
    std::vector<Stand> stands_;
    int track_ = 0;
    std::vector<int32_t> best_pressure_;   // for each kind of tyre
};

}  // namespace rally
