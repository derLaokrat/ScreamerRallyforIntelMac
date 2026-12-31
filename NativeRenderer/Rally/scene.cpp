// SPDX-License-Identifier: GPL-3.0-only
#include "scene.hpp"

namespace rally {

Turned turned(double pitch, double heading, double roll) {
    const double s0 = std::sin(pitch), c0 = std::cos(pitch), s1 = std::sin(heading), c1 = std::cos(heading),
                 s2 = std::sin(roll), c2 = std::cos(roll);
    return {float(c2 * c1 - s2 * s1 * s0), float(-c2 * s1 * s0 - s2 * c1), float(-c0 * s1),
            float(s2 * c0), float(c2 * c0), float(-s0),
            float(s2 * c1 * s0 + c2 * s1), float(c2 * c1 * s0 - s2 * s1), float(c1 * c0)};
}

namespace {
Turned after(const Turned& a, const Turned& b) {
    Turned r{};
    for (size_t i = 0; i < 3; ++i)
        for (size_t k = 0; k < 3; ++k)
            r[3 * i + k] = a[3 * i] * b[k] + a[3 * i + 1] * b[3 + k] + a[3 * i + 2] * b[6 + k];
    return r;
}
}  // namespace

Thing car_thing(const std::string& id, int number, const Model& model, const Pose& pose) {
    Thing thing;
    thing.id = id, thing.car = number;
    thing.place = pose.place, thing.turn = turned(pose.pitch, pose.heading, pose.roll);
    thing.scroll_x = pose.scroll_x, thing.scroll_z = pose.scroll_z;
    thing.in_tunnel = pose.state & kInTunnel;
    thing.animation = int(pose.state);
    // The body leans on its springs, the wheels follow the road.
    const Turned leaning = turned(pose.lean_pitch, 0, pose.lean_roll);
    for (const Model::Panel& panel : model.body)
        thing.parts.push_back({panel.part, panel.place + Vec3{0, pose.lift, 0}, leaning, false, 0});
    for (int i = 0; i < kCorners; ++i) {
        const Vec3 hub = model.hub[i] + Vec3{0, pose.rise[size_t(i)], 0};
        const Turned steered = turned(0, is_front(i) ? pose.steer : 0, 0);
        thing.parts.push_back({model.axle_part[i], hub, steered, false, 0});
        thing.parts.push_back({model.wheel_part[i], hub, after(steered, turned(pose.turn[size_t(i)], 0, 0)), true, pose.spin[size_t(i)]});
    }
    return thing;
}

/// The eye is half a metre behind the place that the game names.
Eye eye_of(const CameraPose& camera) {
    Eye eye;
    eye.turn = turned(camera.pitch, camera.heading, camera.roll);
    eye.place = camera.place + Vec3{eye.turn[2], eye.turn[5], eye.turn[8]} * 128;
    return eye;
}

std::string car_name(size_t number) { return number ? "car " + std::to_string(number) : "car"; }

Scene scene_of(const Race& race, bool mirror) {
    Scene scene;
    for (size_t n = 0; n < race.players().size(); ++n) {
        const Camera& camera = race.camera(n);
        scene.sights.push_back({eye_of(camera.pose()), camera.view(), camera.cuts(), car_name(n), race.own(n).in_tunnel && camera.view() != View::Beside});
    }
    if (mirror && race.players().size() == 1 && race.camera().view() != View::Beside) scene.mirror = eye_of(mirror_pose(race.car()));
    for (size_t n = 0; n < race.racers().size(); ++n) {
        const Racer& racer = race.racers()[n];
        scene.things.push_back(car_thing(car_name(n), racer.model, race.garage().models[size_t(racer.model)], racer.pose));
    }
    if (const Pose* ghost = race.ghost()) {
        const int number = race.ghost_model();
        scene.things.push_back(car_thing("ghost", number, race.garage().models[size_t(number)], *ghost));
    }
    scene.grains = race.grains();
    for (const Spark& spark : race.sparks()) {
        Thing thing;
        thing.id = "spark " + std::to_string(spark.number);
        thing.effect = "aztri";
        thing.place = spark.place;
        thing.turn = turned(spark.angles.x, spark.angles.y, spark.angles.z);
        scene.things.push_back(std::move(thing));
    }
    return scene;
}

}  // namespace rally
