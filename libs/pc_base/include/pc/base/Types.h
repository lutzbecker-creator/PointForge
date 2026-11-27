#pragma once
#include <Eigen/Dense>
#include <cstdint>

namespace pc::base {

using Vec3d    = Eigen::Vector3d;
using Matrix4d = Eigen::Matrix4d;

struct BBox3d {
    Vec3d min = Vec3d::Zero();
    Vec3d max = Vec3d::Zero();
};

// Eigene Farbe, damit pc_base und pc_core ohne Qt-Gui auskommen.
struct Rgb8 {
    uint8_t r = 255;
    uint8_t g = 0;
    uint8_t b = 0;
};

}  // namespace pc::base
