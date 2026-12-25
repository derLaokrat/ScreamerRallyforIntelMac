// SPDX-License-Identifier: GPL-3.0-or-later
#include "course.hpp"

#include <cstring>
#include <fstream>
#include <limits>

namespace rally {

// MARK: - the racing line

namespace {
/// Three control points in a row make one arc of the line; each bend has two arcs.
double blend(const double p[3], double t) {
    const double first = (1 - t) * (1 - t) * 0.5, last = t * t * 0.5;
    return p[0] * first + p[1] * (1 - first - last) + p[2] * last;
}

/// How far along a piece from a to b a place lies: 0 at a, 1 at b.
double along(double x, double z, double ax, double az, double bx, double bz) {
    const double dx = bx - ax, dz = bz - az, size = dx * dx + dz * dz;
    return size == 0 ? 0 : ((x - ax) * dx + (z - az) * dz) / size;
}
}  // namespace

Line::Arc Line::arc(double progress) const {
    const int count = size();
    int bend = int(std::floor(progress));
    double t = (progress - bend) * 2;
    bend = ((bend % count) + count) % count;
    const Bend &a = bends_[bend], &b = bends_[(bend + 1) % count];
    if (t < 1) return {{a.x0, a.x1, b.x0}, {a.z0, a.z1, b.z0}, t};
    return {{a.x1, b.x0, b.x1}, {a.z1, b.z0, b.z1}, t - 1};
}

LinePoint Line::point(const Arc& a) {
    const double x = blend(a.x, a.t), z = blend(a.z, a.t);
    return {x, z, heading(blend(a.x, a.t + 0.002) - x, blend(a.z, a.t + 0.002) - z)};
}

LinePoint Line::at(double progress) const { return point(arc(progress)); }

double Line::distance(double progress) const {
    const int bend = int(progress);
    const double before = bend > 0 ? bends_[bend - 1].distance : 0;
    return before + (bends_[bend].distance - before) * (progress - bend);
}

LinePoint Line::ahead(double progress, double way) const {
    double start = std::floor(progress * 2) / 2;
    Arc a = arc(progress);
    for (;;) {
        const double dx = (a.x[0] - 2 * a.x[1] + a.x[2]) * a.t + a.x[1] - a.x[0];
        const double dz = (a.z[0] - 2 * a.z[1] + a.z[2]) * a.t + a.z[1] - a.z[0];
        const double speed = std::hypot(dx, dz), t = a.t + way / (speed > 0 ? speed : 1);
        if (t < 1) {
            // This can be a little before the arc begins. Then the arc is prolonged backwards.
            a.t = t;
            return point(a);
        }
        start = start + 0.5 >= size() ? 0 : start + 0.5;
        const Arc next = arc(start);
        way -= std::hypot(blend(next.x, 0) - blend(a.x, a.t), blend(next.z, 0) - blend(a.z, a.t));
        a = next;
    }
}

Vec3 Line::mark(double progress) const {
    const LinePoint p = at(progress);
    const int bend = ((int(std::floor(progress)) % size()) + size()) % size();
    const float here = bends_[bend].caution, next = bends_[(bend + 1) % size()].caution;
    return {float(p.x), float(here + (progress - std::floor(progress)) * (next - here)), float(p.z)};
}

/// Looks at the piece of the last time and at its two neighbours, and goes on to a nearer one.
/// What was measured before is not measured again on the way. That is why a car on a side road
/// keeps its place on the main one until both meet, as in the original. There the numbers for
/// the computer drivers also stand where a height should be.
double Line::nearest(double progress, Vec3 place, int& rounds) const {
    const int count = size();
    double start = std::trunc(progress * 2) / 2;
    Vec3 p[4];
    double part[4] = {}, away[3];
    const auto measure = [&](int i) {
        const Vec3 a = p[i] * float(1 - part[i]), b = p[i + 1] * float(part[i]);
        away[i] = rally::length(Vec3{place.x - a.x - b.x, place.y - a.y - b.y, place.z - a.z - b.z});
    };
    for (int i = 0; i < 4; ++i) p[i] = mark(start + (i - 1) * 0.5);
    for (int i = 0; i < 3; ++i) {
        part[i] = std::clamp(along(place.x, place.z, p[i].x, p[i].z, p[i + 1].x, p[i + 1].z), 0.0, 1.0);
        measure(i);
    }
    rounds = 0;
    for (int tries = 0; tries < 4 * count; ++tries) {
        if (away[1] <= away[0] && away[1] <= away[2]) break;
        if (away[1] <= away[0]) {
            start += 0.5;
            std::copy(p + 1, p + 4, p);
            std::copy(part + 1, part + 4, part);
            p[3] = mark(start + 1);
            measure(2);
        } else {
            start -= 0.5;
            std::copy_backward(p, p + 3, p + 4);
            std::copy_backward(part, part + 3, part + 4);
            p[0] = mark(start - 0.5);
            measure(0);
        }
        if (start < 0) start += count, rounds = -1;
        else if (start >= count) start -= count, rounds = 1;
    }
    return start + std::min(part[1], 0.99) / 2;
}

// MARK: - the ground

bool Course::Triangle::holds(double px, double pz) const {
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3;
        if ((double(x[i]) - x[j]) * (pz - z[i]) + (double(z[j]) - z[i]) * (px - x[i]) < 0) return false;
    }
    return true;
}

const Course::Tile* Course::tile(int column, int row) const {
    if (column < 0 || row < 0 || column >= kTiles || row >= kTiles) return nullptr;
    const int32_t index = grid_[row * kTiles + column];
    return index < 0 ? nullptr : &tiles_[index];
}

/// The piece of road under a point. Seams between two pieces can leave a hair's breadth open.
/// So each piece also gets a chance for the places up to 4 cm further on, before the next one
/// is asked. The point moves there with it.
const Course::Triangle* Course::triangle(double& x, double& z) const {
    x = unit(x);
    z = unit(z);
    const Tile* here = tile(int(std::floor((x + kOrigin) / kTileSize)), int(std::floor((z + kOrigin) / kTileSize)));
    if (!here) return nullptr;
    const uint32_t* order = &order_[here->triangles];
    for (uint32_t first = 0, end = 0; first < here->triangle_count; first = end) {
        const int piece = triangles_[order[first]].piece;
        while (end < here->triangle_count && triangles_[order[end]].piece == piece) ++end;
        for (int nudge = 0; nudge < 20; nudge += 4) {
            for (uint32_t i = first; i < end; ++i) {
                const Triangle& t = triangles_[order[i]];
                if (!t.holds(x + nudge, z + nudge)) continue;
                x += nudge;
                z += nudge;
                return &t;
            }
        }
    }
    return nullptr;
}

std::optional<Footing> Course::footing(double x, double z) const {
    const Triangle* t = triangle(x, z);
    if (!t) return std::nullopt;
    const double ax = double(t->x[0]) - t->x[1], ay = double(t->y[0]) - t->y[1], az = double(t->z[0]) - t->z[1];
    const double bx = double(t->x[0]) - t->x[2], by = double(t->y[0]) - t->y[2], bz = double(t->z[0]) - t->z[2];
    const double nx = ay * bz - az * by, ny = bx * az - ax * bz, nz = ax * by - ay * bx;
    if (ny == 0) return std::nullopt;
    const double rise = -((x - t->x[1]) * nx + (z - t->z[1]) * nz) / ny;
    return Footing{unit(rise) + t->y[1], {float(nx), float(ny), float(nz)}, t->kind};
}

bool Course::on_road(double x, double z) const { return triangle(x, z) != nullptr; }

// MARK: - borders and direction

template <class Point>
const Point* Course::nearest(const std::vector<Point>& points, uint32_t Tile::*first, uint32_t Tile::*count, double x,
                             double z) const {
    const int column = int(std::floor((x + kOrigin) / kTileSize)), row = int(std::floor((z + kOrigin) / kTileSize));
    const Point* best = nullptr;
    double best_distance = std::numeric_limits<double>::max();
    for (int r = row - 1; r <= row + 1; ++r) {
        for (int c = column - 1; c <= column + 1; ++c) {
            const Tile* t = tile(c, r);
            if (!t) continue;
            for (uint32_t i = t->*first, end = i + t->*count; i < end; ++i) {
                const double dx = points[i].x - x, dz = points[i].z - z, distance = dx * dx + dz * dz;
                if (distance < best_distance) best_distance = distance, best = &points[i];
            }
        }
    }
    return best;
}

const Border* Course::border(double x, double z) const {
    return nearest(borders_, &Tile::borders, &Tile::border_count, x, z);
}

std::optional<double> Course::direction(double x, double z) const {
    const Way* way = nearest(ways_, &Tile::ways, &Tile::way_count, x, z);
    if (!way) return std::nullopt;
    return way->angle;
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

std::unique_ptr<Course> Course::load(const std::string& path) {
    Reader in(path);
    if (in.count() != 0x33455352) return nullptr;  // "RSE3"
    auto course = std::make_unique<Course>();
    course->track_ = int(in.count());
    course->best_pressure_ = in.list<int32_t>();
    course->kinds_ = in.list<RoadKind>();
    course->triangles_ = in.list<Triangle>();
    course->order_ = in.list<uint32_t>();
    course->borders_ = in.list<Border>();
    course->ways_ = in.list<Way>();
    course->tiles_ = in.list<Tile>();
    course->grid_ = in.list<int32_t>();
    const auto start = in.list<Vec3>();
    course->line_ = Line(in.list<Bend>(), start.empty() ? Vec3{} : start[0]);
    course->notes_ = in.list<Note>();
    course->stands_ = in.list<Stand>();
    if (!in.good() || course->grid_.size() != size_t(kTiles) * kTiles || course->line_.size() < 2 ||
        course->best_pressure_.size() != 3 || course->notes_.empty() || course->stands_.empty())
        return nullptr;
    return course;
}

}  // namespace rally
