// Where a race is seen from.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "car.hpp"

namespace rally {

/// The numbers are those of the original's views.
enum class View { Beside = 1, Inside = 2, Behind = 3, Bonnet = 4, Mirror = 5, Near = 6 };

struct CameraPose {
    Vec3 place;
    float pitch = 0, heading = 0, roll = 0;
};

class Camera {
 public:
    explicit Camera(View view = View::Behind) : view_(view) {}

    void look(View view) { view_ = view; }
    View view() const { return view_; }
    const CameraPose& pose() const { return pose_; }
    /// Counts the cuts: nothing may be blended across one.
    int cuts() const { return cuts_; }

    /// After every step of the car.
    void follow(const Car& car, const Step& step);

 private:
    void chase(const Car& car, const Step& step, double distance, double height, bool cut);
    void bonnet(const Car& car, const Step& step, bool cut);
    void beside(const Car& car, const Step& step, bool cut);
    void aim(Vec3 at);

    View view_, shown_ = View::Mirror;
    CameraPose pose_;
    float distance_ = 0;
    int stand_ = -1, cuts_ = 0;
    float circle_ = 0, swing_ = 0;   // 0 ... 1, for the camera that flies round the car
};

/// The mirror looks back from the driver's place.
CameraPose mirror_pose(const Car& car);

}  // namespace rally
