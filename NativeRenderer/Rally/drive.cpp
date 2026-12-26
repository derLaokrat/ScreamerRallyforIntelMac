// SPDX-License-Identifier: GPL-3.0-only
#include "drive.hpp"

#include <array>
#include <cstdio>
#include <filesystem>
#include <type_traits>

namespace rally {

namespace {
constexpr uint32_t kCode = 0x32445352, kFirstCode = 0x31445352, kMostPoses = 200'000;     // "RSD2", "RSD1"; more than an hour and a half
static_assert(std::is_trivially_copyable_v<Pose>);

/// As the first versions kept it. Their wheels did not stand on the road, so what they say about that has no use.
struct FirstPose {
    Vec3 place;
    float pitch, heading, roll, lean_pitch, lean_roll, lift, steer, shadow[3];
    std::array<float, kCorners> turn, bump, spin;
    uint32_t state;
    float scroll_x, scroll_z, way;

    Pose now() const {
        return {place, pitch, heading, roll, lean_pitch, lean_roll, lift, steer, turn, {}, spin, state, scroll_x, scroll_z, way};
    }
};

struct Head {
    uint32_t code = kCode, pose_size = sizeof(Pose), poses = 0, marks = 0;
    int32_t model = 0, reserved = 0;
    double total = kNoTime, lap = kNoTime;
    Sectors sectors{};
};
}  // namespace

std::optional<BestDrive> load_drive(const std::string& path) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return std::nullopt;
    Head head;
    BestDrive drive;
    const bool read = std::fread(&head, sizeof head, 1, file) == 1, first = head.code == kFirstCode;
    bool good = read && (first || head.code == kCode) && head.pose_size == (first ? sizeof(FirstPose) : sizeof(Pose)) &&
                head.poses <= kMostPoses && head.marks <= 1000 && head.model >= 0 && head.model < 5;
    if (good) {
        drive.lap = head.lap, drive.sectors = head.sectors;
        drive.ghost.model = head.model, drive.ghost.total = head.total;
        drive.ghost.sectors.resize(head.marks);
        drive.ghost.poses.resize(head.poses);
        good = std::fread(drive.ghost.sectors.data(), sizeof(double), head.marks, file) == head.marks;
        if (first) {
            for (Pose& pose : drive.ghost.poses) {
                FirstPose old;
                good = good && std::fread(&old, sizeof old, 1, file) == 1;
                if (good) pose = old.now();
            }
        } else {
            good = good && std::fread(drive.ghost.poses.data(), sizeof(Pose), head.poses, file) == head.poses;
        }
    }
    std::fclose(file);
    return good ? std::optional(std::move(drive)) : std::nullopt;
}

bool save_drive(const std::string& path, const BestDrive& drive) {
    std::error_code failed;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), failed);
    const std::string fresh = path + ".new";
    std::FILE* file = std::fopen(fresh.c_str(), "wb");
    if (!file) return false;
    Head head;
    head.poses = uint32_t(std::min<size_t>(drive.ghost.poses.size(), kMostPoses)), head.marks = uint32_t(drive.ghost.sectors.size());
    head.model = drive.ghost.model, head.total = drive.ghost.total;
    head.lap = drive.lap, head.sectors = drive.sectors;
    bool good = std::fwrite(&head, sizeof head, 1, file) == 1 &&
                std::fwrite(drive.ghost.sectors.data(), sizeof(double), head.marks, file) == head.marks &&
                std::fwrite(drive.ghost.poses.data(), sizeof(Pose), head.poses, file) == head.poses;
    good = std::fclose(file) == 0 && good;
    return good && std::rename(fresh.c_str(), path.c_str()) == 0;
}

}  // namespace rally
