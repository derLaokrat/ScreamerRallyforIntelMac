// The road: what a wheel stands on, where the road ends, which way it runs.
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "math.hpp"

namespace rally {

enum class Ground { Asphalt, Dirt, Stone, Wood, Grass, Gravel, Sand, Snow };

/// How a ground drives, sounds and throws up dust.
struct RoadKind {
    float grip[3] = {};      // for each kind of tyre
    int32_t roughness = 0;   // 0 smooth ... 4 rocky, see bump_at
    int32_t dust = 0;        // bits 0-1: none, light or dark
    int32_t dust_spread = 0;
    int32_t rolling_sound = 0;
    int32_t skid_sound = 0;
    uint32_t color = 0;      // as it is drawn, 0xRRGGBB: its dust has it, too

    /// What it is made of. The game only says how it sounds.
    Ground ground() const {
        switch (rolling_sound) {
            case 0: return skid_sound == 1 ? Ground::Asphalt : Ground::Dirt;
            case 1: return Ground::Stone;
            case 2: return Ground::Wood;
            case 3: return dust_spread < 32 ? Ground::Grass : Ground::Gravel;
            case 4: return Ground::Sand;
            default: return Ground::Snow;
        }
    }
    bool hard() const { return ground() == Ground::Asphalt || ground() == Ground::Stone || ground() == Ground::Wood; }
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

/// What the co-driver says about the next turn, as soon as the car is this near to its beginning.
enum class Turn : int32_t { Left, Right, HardLeft, HardRight, BothWays };
struct Note {
    static constexpr double heard = 8000;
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

/// A place on the racing line. Every bend has two arcs.
struct OnLine {
    int bend = 0, arc = 0;
    float part = 0;        // of the arc that lies behind, 0 ... 1
    float x = 0, z = 0;
    float caution = 0;
    float angle = 0;       // direction of travel
};

/// The smooth line the course is measured along. One bend counts as one step of progress.
class Line {
 public:
    explicit Line(std::vector<Bend> bends = {}, Vec3 start = {}) : bends_(std::move(bends)), start_(start) {}
    Vec3 start() const { return start_; }
    int size() const { return int(bends_.size()); }
    int length() const { return bends_.empty() ? 0 : int(bends_.back().distance); }
    float caution(int bend) const { return bends_[bend].caution; }

    /// The place after so many bends of a round.
    OnLine at(float bends) const;
    /// How far that is, for a place between two whole bends.
    float distance(int bend, float share) const;
    /// The place about `way` further on.
    OnLine ahead(OnLine from, float way) const;
    /// The bends to the point nearest to a place, looked for from the last known one on. `rounds`
    /// tells whether the start line was passed: 1 forwards, -1 backwards.
    Real nearest(float bends, Vec3 place, int& rounds) const;

 private:
    struct Arc {
        float x[3], z[3];
    };
    Arc arc(const OnLine& p) const;
    void find(OnLine& p) const;

    std::vector<Bend> bends_;
    Vec3 start_;  // where the cars line up
};

/// What a co-driver says who knows nothing but the line: every bend of it, and how far it turns.
std::vector<Note> notes_along(const Line& line);

class Course {
 public:
    static std::unique_ptr<Course> load(const std::string& path);

    std::optional<Footing> footing(Spot place) const;
    bool on_road(Spot place) const { return find(place, nullptr); }
    const Border* border(Spot place) const;                  // the nearest one, null far away
    std::optional<float> direction(Spot place) const;

    const RoadKind& kind(int index) const { return kinds_[index]; }
    /// The snow of a course in winter, null in summer.
    const RoadKind* snow() const;
    const Line& line() const { return line_; }
    const std::vector<Note>& notes() const { return notes_; }
    const std::vector<Stand>& stands() const { return stands_; }
    int track() const { return track_; }
    /// The kind of tyre that suits it: for soft ground in Sweden, China and Arizona, and what holds best on a guest from another game.
    int tyres() const { return tyres_; }
    int best_pressure(int tyres) const { return best_pressure_[tyres]; }

 private:
    /// A course is laid out of pieces of road, as a toy track is. Many pieces have the same shape.
    struct Shape {
        int32_t radius, x, z;      // a circle around all of it
        uint32_t faces, face_count;
    };
    /// Three corners, or four that make two triangles.
    struct Face {
        int32_t corners, x[4], y[4], z[4];
        bool holds(Spot p, int a, int b, int c) const;
        bool near(Spot p) const;
    };
    struct Piece {
        int32_t shape, x, y, z;
        int32_t turn;              // 2048 make a full one
        int32_t kind;
    };
    struct Tile {
        uint32_t pieces, piece_count, borders, border_count, ways, way_count;
    };
    static constexpr int kTileBits = 13;

    const Tile* tile(Spot place, int columns, int rows) const;
    bool find(Spot place, Footing* footing) const;
    int grippiest(const std::vector<OnLine>& way) const;
    template <class Point>
    const Point* nearest(const std::vector<Point>& points, uint32_t Tile::*first, uint32_t Tile::*count, Spot place) const;

    std::vector<RoadKind> kinds_;
    std::vector<Shape> shapes_;
    std::vector<Face> faces_;
    std::vector<Piece> pieces_;
    std::vector<Border> borders_;
    std::vector<Way> ways_;
    std::vector<Tile> tiles_;
    std::vector<int32_t> grid_;    // tile index or -1, for a square around the middle
    int across_ = 0;               // so many tiles are its sides long: 256 on our own courses
    Line line_;
    std::vector<Note> notes_;
    std::vector<Stand> stands_;
    int track_ = 0, tyres_ = 1;
    std::vector<int32_t> best_pressure_;   // for each kind of tyre
};

}  // namespace rally
