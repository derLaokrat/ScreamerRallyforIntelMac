// Engine, gears, pedals and steering wheel.
// SPDX-License-Identifier: GPL-3.0-only
#include "car.hpp"

namespace rally {

namespace {

constexpr float kShiftTime = 0.5f;

void shift_gear(Car& car, int by) {
    const CarData& data = *car.data;
    const int gear = car.gear + by;
    if (gear < 0 || gear > data.gears || car.shift_pause > 0) return;
    car.gear = gear;
    car.shift_pause = kShiftTime;
    car.rpm = float(data.gear_ratio[gear] * Real(0.7) * data.max_rpm * (Real(car.now.drive_speed) / data.top_speed) +
                    car.rpm * Real(0.3));
}

void choose_gear(Car& car, const Step& step, int shift) {
    const CarData& data = *car.data;
    if (data.automatic) car.shift_pause = std::max(car.shift_pause - step.clock, 0.0f);
    if (!step.started) {
        car.gear = 0;
    } else if (!data.automatic && !car.computer) {
        if (shift != 0) shift_gear(car, shift);
        else car.shift_pause = 0;  // the lever is free again
    } else {
        if (car.gear == 0) {
            car.gear = 1;
            car.shift_pause = kShiftTime;
        }
        const Real push = car.throttle * 0.1;
        const bool firm = car.now.grounded >= 1;
        if (car.rpm > data.max_rpm * Real(0.8) - push) {
            if (firm && std::abs(car.traction) > 0.89) shift_gear(car, 1);
        } else if (car.rpm < data.max_rpm * Real(0.55) + push && car.gear > 1 && firm) {
            shift_gear(car, -1);
        }
    }
}

}  // namespace

void run_engine(Car& car, const Step& step, int shift) {
    const CarData& data = *car.data;
    Motion& now = car.now;
    choose_gear(car, step, shift);
    const Real max = data.max_rpm, top = data.top_speed, ratio = data.gear_ratio[car.gear];
    float& rpm = car.rpm;
    rpm = std::min(rpm, float(double(max * 1.1)));

    // The road turns the engine ...
    if (car.gear != 0 && now.grounded > 0) {
        const double share = std::min(double(Real(step.time) * 4 * std::abs(car.traction)), 1.0);
        rpm = float(share * Real(now.speed) * std::abs(std::cos(Real(car.drift))) * (max / top) * ratio +
                    (1 - Real(float(share))) * rpm);
    }
    // ... and the throttle does.
    const Real x = float(rpm / max) * Real(car.gear == 0 ? 1.5 : 1.6) - 1 + ratio * 0.22;
    float torque = float((1 - x * x) * (ratio * ratio) * 0.8);
    if (torque < 0) torque *= 2;
    const Real broken = std::max(car.damage.engine - 1, 0.0f);
    const float push = float((1 - broken * 0.3) * (torque * max * car.throttle * data.power));
    float drag = car.gear == 0 ? 0 : float(ratio * 0.5 * car.traction * now.grounded * max * now.speed / top);
    drag = float(max * 0.2 + drag);
    rpm = std::max(float((Real(push) - drag) * step.time + rpm), 0.0f);
    rpm = std::min(rpm, now.grounded > 0 ? float(double(max * 0.98)) : data.max_rpm);

    if (car.gear == 0) {
        now.drive_speed = now.speed;
    } else {
        if (now.grounded > 0) {
            now.drive_speed = float(rpm / ratio * (top / max));
            // Computer drivers hold back a little, and more so when somebody wants to pass.
            if (car.behind) now.drive_speed -= 2.5f;
            if (car.computer) now.drive_speed -= car.handicap;
        }
        if (now.drive_speed < 10 && car.throttle < 0.1) now.drive_speed = 0;
    }
}

void use_pedals(Car& car, const Controls& controls) {
    car.throttle = std::clamp(controls.throttle, 0.0f, 1.0f);
    const float brake = std::clamp(controls.brake, 0.0f, 1.0f);
    car.turn_brake = brake * car.data->front_brake;
    car.brake = brake - car.turn_brake;
}

void turn_wheel(Car& car, const Controls& controls) {
    car.steer = -std::clamp(controls.steer, -1.0f, 1.0f) * car.data->max_steer;
}

void steer(Car& car, const Step& step) {
    // The faster, the less the front wheels turn; more throttle takes some away too.
    const Real calm = Real(car.now.speed) * 4 / car.data->top_speed + 2;
    const Real c = std::cos(Real(car.drift)), square = c * c;
    float turn = float(car.steer / calm * (1.6 - car.throttle * Real(0.6)) * (square * square));
    // Into the slide it takes more.
    if (car.drift * turn > 0) turn = float((std::abs(std::sin(Real(car.drift))) * 1.5 + 1) * turn);
    if (car.computer) car.steer_now = turn;
    else step.smooth.follow(car.steer_now, turn, int(21 - Real(car.data->suspension) * 5));
    if (car.parked) {
        car.steer_now = car.steer = car.throttle = car.turn_brake = 0;
        car.brake = 1;
    }
}

}  // namespace rally
