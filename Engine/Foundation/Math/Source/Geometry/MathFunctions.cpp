// The out-of-line functions of Math.hpp (ComposeTransform); not derived. Godot's is_equal_approx,
// here until MATH-2, is constexpr in Approx.hpp, as Godot 4.8 made it.
#include "Math.hpp"

namespace Runic::Math {

Mat4 ComposeTransform(const Vec3 &translation, const Quat &rotation, const Vec3 &scale) {
    const Mat3 r = ToMat3(rotation);
    Mat4 m(r[0][0] * scale.x, r[0][1] * scale.x, r[0][2] * scale.x, 0.0f, //
           r[1][0] * scale.y, r[1][1] * scale.y, r[1][2] * scale.y, 0.0f, //
           r[2][0] * scale.z, r[2][1] * scale.z, r[2][2] * scale.z, 0.0f, //
           translation.x, translation.y, translation.z, 1.0f);
    return m;
}

} // namespace Runic::Math
