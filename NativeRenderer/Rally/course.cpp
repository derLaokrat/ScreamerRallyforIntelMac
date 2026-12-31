// SPDX-License-Identifier: GPL-3.0-only
#include "course.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>

namespace rally {

// MARK: - the racing line

/// Three control points in a row make one arc of the line.
Line::Arc Line::arc(const OnLine& p) const {
    const Bend &a = bends_[p.bend], &b = bends_[(p.bend + 1) % size()];
    if (p.arc == 0) return {{a.x0, a.x1, b.x0}, {a.z0, a.z1, b.z0}};
    return {{a.x1, b.x0, b.x1}, {a.z1, b.z0, b.z1}};
}

/// The point on the map that belongs to a place on the line, and the direction there.
void Line::find(OnLine& p) const {
    const Arc a = arc(p);
    const auto curve = [](const float c[3], Real first, Real last) {
        return float(first * c[0] + (1 - (first + last)) * c[1] + last * c[2]);
    };
    const auto first = [](Real t) { return (1 - t) * (1 - t) * 0.5; };
    const Real t = p.part;
    p.x = curve(a.x, first(t), t * t * 0.5);
    p.z = curve(a.z, first(t), t * t * 0.5);
    const float here = bends_[p.bend].caution, next = bends_[(p.bend + 1) % size()].caution;
    p.caution = float((p.arc + t) * (next - here) * 0.5 + here);

    // The direction is that to a point a little further on.
    const Real beyond = t + 0.002f;
    const float u = float(beyond);
    const Real dx = Real(curve(a.x, first(u), beyond * u * 0.5)) - p.x;
    const Real dz = Real(curve(a.z, first(u), beyond * u * 0.5)) - p.z;
    const Real size = std::sqrt(dz * float(dz) + dx * float(dx));
    const float to_x = float(float(dx) * (1 / size)), to_z = float(float(dz) * (1 / size));
    const float turn = float(std::acos(Real(to_x)));
    p.angle = to_z > 0 ? turn + kQuarterTurn : kFullTurn + kQuarterTurn - turn;
    while (p.angle >= kFullTurn) p.angle -= kFullTurn;
}

OnLine Line::at(float bends) const {
    const int count = size(), bend = int(Real(count) + bends);
    OnLine p;
    p.bend = bend % count;
    p.part = float((Real(bends) - (bend - count)) * 2);
    if (p.part >= 1) p.part -= 1, p.arc = 1;
    find(p);
    return p;
}

float Line::distance(int bend, float share) const {
    const Real before = bend > 0 ? bends_[bend - 1].distance : 0;
    return float(Real(bends_[bend].distance) * share + (1 - Real(share)) * before);
}

OnLine Line::ahead(OnLine p, float way) const {
    Spot last{int(p.x), int(p.z)};
    for (;;) {
        const Arc a = arc(p);
        const auto speed_of = [&](const float c[3]) { return (Real(c[0]) - Real(c[1]) * 2 + c[2]) * p.part + c[1] - c[0]; };
        const Real dx = speed_of(a.x), dz = speed_of(a.z);
        const float speed = float(double(std::sqrt(Real(double(dx * dx + dz * dz)))));
        p.part = float(Real(way) / (speed == 0 ? 1 : speed) + p.part);
        if (p.part < 1) break;
        p.part = 0;
        if (p.arc == 1) p.bend = (p.bend + 1) % size();
        p.arc = 1 - p.arc;
        find(p);
        const Real ex = Real(p.x) - last.x, ez = Real(p.z) - last.z;
        way = float(way - Real(double(std::sqrt(Real(double(ex * ex + ez * ez))))));
        last = {int(p.x), int(p.z)};
    }
    find(p);
    return p;
}

/// Looks at the piece of the last time and at its two neighbours, and goes on to a nearer one.
/// What was measured before is not measured again on the way. That is why a car on a side road
/// keeps its place on the main one until both meet, as in the original. There the numbers for
/// the computer drivers also stand where a height should be.
Real Line::nearest(float start, Vec3 place, int& rounds) const {
    const int count = size();
    Vec3 p[4];
    float part[4] = {};
    Real away[3];
    const auto mark = [&](float bends) {
        const OnLine there = at(bends);
        return Vec3{there.x, there.caution, there.z};
    };
    // At a corner two pieces are equally near, and the last bit decides. So every number is cut
    // here where the original did it, which is not the same at first and on the way.
    const auto measure = [&](int i, bool first) {
        const Vec3 a = p[i] * (1 - Real(part[i])), b = p[i + 1] * part[i];
        const Real y = Real(place.y) - a.y, z = Real(place.z) - a.z;
        const Real dx = Real(place.x - a.x) - b.x, dy = (first ? y : float(y)) - b.y, dz = float((first ? z : float(z)) - b.z);
        away[i] = float(std::sqrt(dx * float(dx) + dy * float(dy) + dz * dz));
    };
    for (int i = 0; i < 4; ++i) p[i] = mark(start + float(i - 1) * 0.5f);
    for (int i = 0; i < 3; ++i) {
        part[i] = std::clamp(along(place, p[i], p[i + 1]), 0.0f, 1.0f);
        measure(i, true);
    }
    rounds = 0;
    for (int tries = 0; tries < 4 * count; ++tries) {
        if (away[1] <= away[0] && away[1] <= away[2]) break;
        if (away[1] <= away[0]) {
            start += 0.5f;
            std::copy(p + 1, p + 4, p);
            std::copy(part + 1, part + 4, part);
            p[3] = mark(start + 1);
            measure(2, false);
        } else {
            start -= 0.5f;
            std::copy_backward(p, p + 3, p + 4);
            std::copy_backward(part, part + 3, part + 4);
            p[0] = mark(start - 0.5f);
            measure(0, false);
        }
        if (start < 0) start += float(count), rounds = -1;
        else if (start >= float(count)) start -= float(count), rounds = 1;
    }
    return std::min(part[1], 0.99f) * Real(0.5) + start;
}

// MARK: - the ground

bool Course::Face::near(Spot p) const {
    const auto [left, right] = std::minmax_element(x, x + corners);
    const auto [front, back] = std::minmax_element(z, z + corners);
    return p.x >= *left && p.x <= *right && p.z >= *front && p.z <= *back;
}

/// Whether a place lies in the triangle of three of the corners.
bool Course::Face::holds(Spot p, int a, int b, int c) const {
    const auto inside = [&](int i, int j) {
        return (x[i] - x[j]) * (p.z - z[i]) + (z[j] - z[i]) * (p.x - x[i]) >= 0;
    };
    return inside(a, b) && inside(b, c) && inside(c, a);
}

const Course::Tile* Course::tile(Spot place, int columns, int rows) const {
    const int column = (place.x >> kTileBits) + across_ / 2 + columns, row = (place.z >> kTileBits) + across_ / 2 + rows;
    if (column < 0 || row < 0 || column >= across_ || row >= across_) return nullptr;
    const int32_t index = grid_[row * across_ + column];
    return index < 0 ? nullptr : &tiles_[index];
}

/// The road under a place: first in its own tile, then in those around. Seams between two pieces
/// can leave a hair's breadth open. So each piece also gets a chance for the places up to 4 cm
/// further on, before the next one is asked.
bool Course::find(Spot place, Footing* footing) const {
    static constexpr int kAround[][2] = {{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, -1}, {1, -1}, {-1, 1}};
    for (const auto [columns, rows] : kAround) {
        const Tile* here = tile(place, columns, rows);
        for (uint32_t n = 0; here && n < here->piece_count; ++n) {
            const Piece& piece = pieces_[here->pieces + n];
            const Shape& shape = shapes_[piece.shape];
            const Spot from{place.x - piece.x, place.z - piece.z};
            const int dx = from.x - shape.x, dz = from.z - shape.z;
            if (dx * dx + dz * dz > shape.radius * shape.radius) continue;

            const float angle = float(Real(piece.turn) / 1024 * kHalfTurn);
            Spot p = seen_from(angle, from);
            for (int tries = 0; tries < 5; ++tries, p.x += 4, p.z += 4) {
                for (uint32_t f = 0; f < shape.face_count; ++f) {
                    const Face& face = faces_[shape.faces + f];
                    if (!face.near(p)) continue;
                    const int b = face.holds(p, 0, 1, 2) ? 1 : face.corners == 4 && face.holds(p, 0, 2, 3) ? 2 : 0;
                    if (b == 0) continue;
                    if (!footing) return true;

                    const int ax = face.x[0] - face.x[b], bx = face.x[0] - face.x[b + 1];
                    const int ay = face.y[0] - face.y[b], by = face.y[0] - face.y[b + 1];
                    const int az = face.z[0] - face.z[b], bz = face.z[0] - face.z[b + 1];
                    const int nx = ay * bz - az * by, ny = bx * az - ax * bz, nz = ax * by - ay * bx;
                    if (ny == 0) continue;
                    const int rise = -((p.x - face.x[b]) * nx + (p.z - face.z[b]) * nz) / ny;
                    const Spot slope = seen_from(-angle, {nx, nz});
                    *footing = {float(rise + face.y[b] + piece.y), {float(slope.x), float(ny), float(slope.z)}, piece.kind};
                    return true;
                }
            }
        }
    }
    return false;
}

std::optional<Footing> Course::footing(Spot place) const {
    Footing found;
    return find(place, &found) ? std::optional(found) : std::nullopt;
}

// MARK: - borders and direction

template <class Point>
const Point* Course::nearest(const std::vector<Point>& points, uint32_t Tile::*first, uint32_t Tile::*count,
                             Spot place) const {
    const Point* best = nullptr;
    int least = std::numeric_limits<int>::max();
    for (int rows = -1; rows <= 1; ++rows) {
        for (int columns = -1; columns <= 1; ++columns) {
            const Tile* here = tile(place, columns, rows);
            for (uint32_t n = 0; here && n < here->*count; ++n) {
                const Point& point = points[here->*first + n];
                const int dx = int(point.x) - place.x, dz = int(point.z) - place.z, away = dx * dx + dz * dz;
                if (away < least) least = away, best = &point;
            }
        }
    }
    return best;
}

const RoadKind* Course::snow() const {
    const auto found = std::find_if(kinds_.begin(), kinds_.end(), [](const RoadKind& road) { return road.ground() == Ground::Snow; });
    return found == kinds_.end() ? nullptr : &*found;
}

const Border* Course::border(Spot place) const { return nearest(borders_, &Tile::borders, &Tile::border_count, place); }

std::optional<float> Course::direction(Spot place) const {
    const Way* way = nearest(ways_, &Tile::ways, &Tile::way_count, place);
    return way ? std::optional(way->angle) : std::nullopt;
}

// MARK: - the co-driver

namespace {
/// The line as points at the same distance from each other.
std::vector<OnLine> points_along(const Line& line, double step) {
    std::vector<OnLine> points;
    for (int n = 0; n < line.size() * 256; ++n) {
        const OnLine p = line.at(float(n) / 256);
        if (points.empty() || std::hypot(p.x - points.back().x, p.z - points.back().z) >= step) points.push_back(p);
    }
    return points;
}
}  // namespace

/// The numbers follow the notes of the other six courses: where they lie and what they call hard.
std::vector<Note> notes_along(const Line& line) {
    constexpr int kAround = 5, kPause = 12, kBefore = 10;           // points
    constexpr double kBending = 0.4, kBend = 30, kHard = 70;        // degrees: from one point to the next, and of a whole bend
    const auto points = points_along(line, 200);
    const int count = int(points.size());
    // How far the line turns at a point, to the right above 0, and on average around it.
    const auto turn = [&](int n) {
        const float here = points[(n + count) % count].angle, next = points[(n + count + 1) % count].angle;
        return std::remainder(double(here) - next, double(kFullTurn)) * 360 / kFullTurn;
    };
    std::vector<int> side(count);
    for (int n = 0; n < count; ++n) {
        double sum = 0;
        for (int i = -kAround; i <= kAround; ++i) sum += turn(n + i);
        const double mean = sum / (2 * kAround + 1);
        side[n] = mean > kBending ? 1 : mean < -kBending ? -1 : 0;
    }
    std::vector<Note> notes;
    const int first = int(std::find(side.begin(), side.end(), 0) - side.begin());
    for (int n = first; n < first + count; ++n) {
        const int way = side[n % count];
        if (!way) continue;
        // A bend may ease for a moment. It ends where the line goes straight on or turns back.
        int last = n;
        for (int i = n; i < first + count && i - last <= kPause && side[i % count] != -way; ++i)
            if (side[i % count]) last = i;
        double whole = 0;
        for (int i = n; i <= last; ++i) whole += turn(i % count);
        const OnLine& at = points[(n - kBefore + count) % count];
        n = last;
        if (std::abs(whole) < kBend) continue;
        const bool hard = std::abs(whole) >= kHard;
        notes.push_back({at.x, at.z, whole > 0 ? (hard ? Turn::HardRight : Turn::Right) : (hard ? Turn::HardLeft : Turn::Left)});
    }
    return notes;
}

// MARK: - reading a course

namespace {
class Reader {
 public:
    explicit Reader(const std::string& path) : file_(path, std::ios::binary) {}
    bool good() const { return bool(file_); }
    uint32_t count() {
        uint32_t n = 0;
        file_.read(reinterpret_cast<char*>(&n), 4);
        return file_ ? n : 0;
    }
    template <class T>
    std::vector<T> list() {
        std::vector<T> items(count());
        file_.read(reinterpret_cast<char*>(items.data()), std::streamsize(items.size() * sizeof(T)));
        return items;
    }

 private:
    std::ifstream file_;
};
}  // namespace

int Course::grippiest(const std::vector<OnLine>& way) const {
    double grip[3] = {};
    for (const OnLine& p : way)
        if (const auto there = footing({int(p.x), int(p.z)}))
            for (int tyre = 0; tyre < 3; ++tyre) grip[tyre] += kinds_[there->kind].grip[tyre];
    return int(std::max_element(grip, grip + 3) - grip);
}

std::unique_ptr<Course> Course::load(const std::string& path) {
    Reader in(path);
    if (in.count() != 0x34455352) return nullptr;  // "RSE4"
    auto course = std::make_unique<Course>();
    course->track_ = int(in.count());
    course->best_pressure_ = in.list<int32_t>();
    course->kinds_ = in.list<RoadKind>();
    course->shapes_ = in.list<Shape>();
    course->faces_ = in.list<Face>();
    course->pieces_ = in.list<Piece>();
    course->borders_ = in.list<Border>();
    course->ways_ = in.list<Way>();
    course->tiles_ = in.list<Tile>();
    course->grid_ = in.list<int32_t>();
    const auto start = in.list<Vec3>();
    course->line_ = Line(in.list<Bend>(), start.empty() ? Vec3{} : start[0]);
    course->notes_ = in.list<Note>();
    course->stands_ = in.list<Stand>();
    course->across_ = int(std::lround(std::sqrt(double(course->grid_.size()))));
    if (!in.good() || course->across_ < 2 || course->across_ % 2 || size_t(course->across_) * size_t(course->across_) != course->grid_.size() || course->line_.size() < 2 ||
        course->best_pressure_.size() != 3 || course->notes_.empty() || course->stands_.empty())
        return nullptr;
    // The co-driver takes his notes in their order and waits for the car to come near the next one.
    // Those of the stadium belong to another course. The first lies far outside of the hall, so in
    // the original he never says a word there. He gets some that fit.
    const Note& note = course->notes_.front();
    const auto points = points_along(course->line_, 200);
    if (std::none_of(points.begin(), points.end(), [&](const OnLine& p) { return std::hypot(p.x - note.x, p.z - note.z) < Note::heard; }))
        if (auto fitting = notes_along(course->line_); !fitting.empty()) course->notes_ = std::move(fitting);
    course->tyres_ = course->track_ < 7 ? (course->track_ == 1 || course->track_ == 2 || course->track_ == 5 ? 2 : 1) : course->grippiest(points);
    return course;
}

}  // namespace rally
