// Engine, gears, pedals and steering wheel.
// SPDX-License-Identifier: GPL-3.0-or-later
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
    car.rpm = float(car.rpm * 0.3 +
                    car.now.drive_speed / data.top_speed * data.gear_ratio[gear] * 0.7 * data.max_rpm);
}

void choose_gear(Car& car, const Step& step, int shift) {
    const CarData& data = *car.data;
    if (data.automatic) car.shift_pause = std::max(float(car.shift_pause - step.clock), 0.0f);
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
        const double push = car.throttle * 0.1;
        const bool firm = car.now.grounded >= 1;
        if (car.rpm > data.max_rpm * 0.8 - push) {
            if (firm && std::abs(car.traction) > 0.89) shift_gear(car, 1);
        } else if (car.rpm < data.max_rpm * 0.55 + push && car.gear > 1 && firm) {
            shift_gear(car, -1);
        }
    }
}

}  // namespace

void run_engine(Car& car, const Step& step, int shift) {
    const CarData& data = *car.data;
    choose_gear(car, step, shift);
    const double max = data.max_rpm, top = data.top_speed, ratio = data.gear_ratio[car.gear];
    double rpm = std::min(double(car.rpm), max * 1.1);

    // The road turns the engine ...
    if (car.gear != 0 && car.now.grounded > 0) {
        const double share = std::min(step.time * 4 * std::abs(car.traction), 1.0);
        rpm = (1 - share) * rpm + max / top * std::abs(std::cos(car.drift)) * share * car.now.speed * ratio;
    }
    // ... and the throttle does.
    const double x = rpm / max * (car.gear == 0 ? 1.5 : 1.6) - 1 + ratio * 0.22;
    double torque = (1 - x * x) * ratio * ratio * 0.8;
    if (torque < 0) torque *= 2;
    const double push = torque * max * car.throttle * data.power * (1 - std::max(car.damage.engine - 1, 0.0f) * 0.3);
    double drag = max * 0.2;
    if (car.gear != 0) drag += ratio * 0.5 * car.traction * car.now.grounded * max * car.now.speed / top;
    rpm = std::clamp(rpm + (push - drag) * step.time, 0.0, car.now.grounded > 0 ? max * 0.98 : max);
    car.rpm = float(rpm);

    if (car.gear == 0) {
        car.now.drive_speed = car.now.speed;
    } else {
        // Computer drivers hold back a little, and more so when somebody wants to pass.
        const double hold_back = (car.computer ? car.handicap : 0) + (car.behind ? 2.5 : 0);
        if (car.now.grounded > 0) car.now.drive_speed = float(top / max * (rpm / ratio) - hold_back);
        if (car.now.drive_speed < 10 && car.throttle < 0.1f) car.now.drive_speed = 0;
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
    const double calm = 4 * car.now.speed / car.data->top_speed + 2;
    double turn = (1.6 - car.throttle * 0.6) * car.steer / calm * std::pow(std::cos(car.drift), 4);
    // Into the slide it takes more.
    if (car.drift * turn > 0) turn *= 1 + std::abs(std::sin(car.drift)) * 1.5;
    if (car.computer) car.steer_now = float(turn);
    else step.smooth.follow(car.steer_now, turn, int(21 - car.data->suspension * 5));
    if (car.parked) {
        car.steer_now = car.steer = car.throttle = car.turn_brake = 0;
        car.brake = 1;
    }
}

}  // namespace rally
