#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "math/vk_math.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>

using namespace aim::math;

namespace {

bool feq(float actual, float expected, float eps = 1.0e-4f) {
    return std::fabs(actual - expected) <= eps;
}

bool veq2(const vec2& actual, const vec2& expected, float eps = 1.0e-4f) {
    return feq(actual.x, expected.x, eps) && feq(actual.y, expected.y, eps);
}

bool veq3(const vec3& actual, const vec3& expected, float eps = 1.0e-4f) {
    return feq(actual.x, expected.x, eps) && feq(actual.y, expected.y, eps) &&
           feq(actual.z, expected.z, eps);
}

bool veq4(const vec4& actual, const vec4& expected, float eps = 1.0e-4f) {
    return feq(actual.x, expected.x, eps) && feq(actual.y, expected.y, eps) &&
           feq(actual.z, expected.z, eps) && feq(actual.w, expected.w, eps);
}

bool meq(const mat4& actual, const mat4& expected, float eps = 1.0e-4f) {
    for (std::size_t col = 0; col < 4; ++col) {
        if (!veq4(actual.col[col], expected.col[col], eps)) {
            return false;
        }
    }
    return true;
}

bool qeq(const quat& actual, const quat& expected, float eps = 1.0e-4f) {
    return feq(actual.x, expected.x, eps) && feq(actual.y, expected.y, eps) &&
           feq(actual.z, expected.z, eps) && feq(actual.w, expected.w, eps);
}

bool qsame_rotation(const quat& actual, const quat& expected, float eps = 1.0e-4f) {
    return feq(std::fabs(dot(actual, expected)), 1.0f, eps);
}

vec3 project_ndc(const mat4& matrix, const vec3& point) {
    const vec4 clip = matrix * vec4{point, 1.0f};
    return clip.xyz() / clip.w;
}

bool all_finite(const Frustum& frustum) {
    for (const Plane& plane : frustum.planes) {
        if (!std::isfinite(plane.abcd.x) || !std::isfinite(plane.abcd.y) ||
            !std::isfinite(plane.abcd.z) || !std::isfinite(plane.abcd.w)) {
            return false;
        }
    }
    return true;
}

} // namespace

TEST_CASE("math scalar helpers and constants") {
    CHECK(std::string(simd_backend_name()).size() > 0u);
    CHECK(feq(radians(180.0f), kPi));
    CHECK(feq(degrees(kPi), 180.0f));
    CHECK(feq(degrees(radians(57.0f)), 57.0f));
    CHECK(feq(clamp(5.0f, 0.0f, 10.0f), 5.0f));
    CHECK(feq(clamp(-2.0f, 0.0f, 10.0f), 0.0f));
    CHECK(feq(clamp(42.0f, 0.0f, 10.0f), 10.0f));
    CHECK(feq(saturate(-0.5f), 0.0f));
    CHECK(feq(saturate(1.5f), 1.0f));
    CHECK(feq(lerp(2.0f, 6.0f, 0.25f), 3.0f));
    CHECK(approx_equal(1.0f, 1.0f + 1.0e-6f));
    CHECK_FALSE(approx_equal(1.0f, 1.1f));
}

TEST_CASE("vec2 arithmetic and helpers") {
    const vec2 a{3.0f, 4.0f};
    const vec2 b{1.0f, -2.0f};
    CHECK(veq2(a + b, {4.0f, 2.0f}));
    CHECK(veq2(a - b, {2.0f, 6.0f}));
    CHECK(veq2(a * b, {3.0f, -8.0f}));
    CHECK(veq2(a / vec2{1.0f, 2.0f}, {3.0f, 2.0f}));
    CHECK(veq2(a * 2.0f, {6.0f, 8.0f}));
    CHECK(veq2(2.0f * a, {6.0f, 8.0f}));
    CHECK(veq2(a / 2.0f, {1.5f, 2.0f}));
    CHECK(veq2(-a, {-3.0f, -4.0f}));
    CHECK(feq(dot(a, b), -5.0f));
    CHECK(feq(length_sq(a), 25.0f));
    CHECK(feq(length(a), 5.0f));
    CHECK(veq2(normalize(a), {0.6f, 0.8f}));
    CHECK(veq2(normalize(vec2{0.0f, 0.0f}), {0.0f, 0.0f}));
    CHECK(veq2(lerp(a, b, 0.5f), {2.0f, 1.0f}));
    CHECK(feq(a[0], 3.0f));
    CHECK(feq(a[1], 4.0f));

    vec2 accum{1.0f, 1.0f};
    accum += vec2{2.0f, 3.0f};
    CHECK(veq2(accum, {3.0f, 4.0f}));
    accum -= vec2{1.0f, 1.0f};
    CHECK(veq2(accum, {2.0f, 3.0f}));
    accum *= 3.0f;
    CHECK(veq2(accum, {6.0f, 9.0f}));
    accum /= 3.0f;
    CHECK(veq2(accum, {2.0f, 3.0f}));
    CHECK(veq2(vec2{5.0f}, {5.0f, 5.0f}));
}

TEST_CASE("vec3 arithmetic cross normalize lerp and min/max") {
    const vec3 a{1.0f, 2.0f, 3.0f};
    const vec3 b{4.0f, -5.0f, 6.0f};
    CHECK(veq3(a + b, {5.0f, -3.0f, 9.0f}));
    CHECK(veq3(a - b, {-3.0f, 7.0f, -3.0f}));
    CHECK(veq3(a * b, {4.0f, -10.0f, 18.0f}));
    CHECK(veq3(a / vec3{1.0f, 2.0f, 3.0f}, {1.0f, 1.0f, 1.0f}));
    CHECK(veq3(a * 2.0f, {2.0f, 4.0f, 6.0f}));
    CHECK(veq3(2.0f * a, {2.0f, 4.0f, 6.0f}));
    CHECK(veq3(a / 2.0f, {0.5f, 1.0f, 1.5f}));
    CHECK(veq3(-a, {-1.0f, -2.0f, -3.0f}));
    CHECK(feq(dot(a, b), 12.0f));
    CHECK(veq3(cross(vec3{1.0f, 0.0f, 0.0f}, vec3{0.0f, 1.0f, 0.0f}), {0.0f, 0.0f, 1.0f}));
    CHECK(veq3(cross(vec3{0.0f, 1.0f, 0.0f}, vec3{1.0f, 0.0f, 0.0f}), {0.0f, 0.0f, -1.0f}));
    CHECK(veq3(cross(a, b), {27.0f, 6.0f, -13.0f}));
    CHECK(feq(length(vec3{3.0f, 4.0f, 0.0f}), 5.0f));
    CHECK(feq(length_sq(vec3{1.0f, 2.0f, 2.0f}), 9.0f));
    CHECK(feq(distance(vec3{0.0f, 0.0f, 0.0f}, vec3{3.0f, 4.0f, 0.0f}), 5.0f));
    CHECK(feq(distance_sq(a, b), 67.0f));
    CHECK(veq3(normalize(vec3{0.0f, 3.0f, 4.0f}), {0.0f, 0.6f, 0.8f}));
    CHECK(veq3(normalize(vec3{0.0f, 0.0f, 0.0f}), {0.0f, 0.0f, 0.0f}));
    CHECK(veq3(safe_normalize(vec3{0.0f, 0.0f, 0.0f}, vec3{0.0f, 1.0f, 0.0f}), {0.0f, 1.0f, 0.0f}));
    CHECK(veq3(min_vec(a, b), {1.0f, -5.0f, 3.0f}));
    CHECK(veq3(max_vec(a, b), {4.0f, 2.0f, 6.0f}));
    CHECK(veq3(abs_vec(vec3{-1.0f, 2.0f, -3.0f}), {1.0f, 2.0f, 3.0f}));
    CHECK(veq3(lerp(a, b, 0.5f), {2.5f, -1.5f, 4.5f}));
    CHECK(veq3(reflect(vec3{1.0f, -1.0f, 0.0f}, vec3{0.0f, 1.0f, 0.0f}), {1.0f, 1.0f, 0.0f}));
    CHECK(veq2(a.xy(), {1.0f, 2.0f}));
    CHECK(feq(a[2], 3.0f));

    vec3 accum{1.0f, 1.0f, 1.0f};
    accum += vec3{1.0f, 2.0f, 3.0f};
    CHECK(veq3(accum, {2.0f, 3.0f, 4.0f}));
    accum *= 2.0f;
    CHECK(veq3(accum, {4.0f, 6.0f, 8.0f}));
}

TEST_CASE("vec4 arithmetic in the active SIMD backend") {
    const vec4 a{1.0f, 2.0f, 3.0f, 4.0f};
    const vec4 b{5.0f, 6.0f, 7.0f, 8.0f};
    CHECK(veq4(a + b, {6.0f, 8.0f, 10.0f, 12.0f}));
    CHECK(veq4(b - a, {4.0f, 4.0f, 4.0f, 4.0f}));
    CHECK(veq4(a * b, {5.0f, 12.0f, 21.0f, 32.0f}));
    CHECK(veq4(b / a, {5.0f, 3.0f, 7.0f / 3.0f, 2.0f}));
    CHECK(veq4(a * 2.0f, {2.0f, 4.0f, 6.0f, 8.0f}));
    CHECK(veq4(2.0f * a, {2.0f, 4.0f, 6.0f, 8.0f}));
    CHECK(veq4(a / 2.0f, {0.5f, 1.0f, 1.5f, 2.0f}));
    CHECK(veq4(-a, {-1.0f, -2.0f, -3.0f, -4.0f}));
    CHECK(feq(dot(a, b), 70.0f));
    CHECK(feq(length_sq(a), 30.0f));
    CHECK(feq(length(vec4{2.0f, 0.0f, 0.0f, 0.0f}), 2.0f));
    CHECK(veq4(normalize(vec4{2.0f, 0.0f, 0.0f, 0.0f}), {1.0f, 0.0f, 0.0f, 0.0f}));
    CHECK(veq4(normalize(vec4{0.0f, 0.0f, 0.0f, 0.0f}), {0.0f, 0.0f, 0.0f, 0.0f}));
    CHECK(veq4(lerp(a, b, 0.5f), {3.0f, 4.0f, 5.0f, 6.0f}));
    CHECK(veq4(min_vec(a, b), {1.0f, 2.0f, 3.0f, 4.0f}));
    CHECK(veq4(max_vec(a, b), {5.0f, 6.0f, 7.0f, 8.0f}));
    CHECK(veq3(a.xyz(), {1.0f, 2.0f, 3.0f}));
    CHECK(veq2(a.xy(), {1.0f, 2.0f}));
    CHECK(feq(a[3], 4.0f));

    vec4 accum = a;
    accum += b;
    CHECK(veq4(accum, {6.0f, 8.0f, 10.0f, 12.0f}));
    accum -= b;
    CHECK(veq4(accum, a));
    accum *= 3.0f;
    CHECK(veq4(accum, {3.0f, 6.0f, 9.0f, 12.0f}));
    accum /= 3.0f;
    CHECK(veq4(accum, a));
}

TEST_CASE("quat axis-angle euler and rotate") {
    const quat yaw90 = quat::from_axis_angle(vec3{0.0f, 1.0f, 0.0f}, radians(90.0f));
    CHECK(veq3(yaw90.rotate(vec3{0.0f, 0.0f, -1.0f}), {-1.0f, 0.0f, 0.0f}));
    CHECK(veq3(yaw90.rotate(vec3{1.0f, 0.0f, 0.0f}), {0.0f, 0.0f, -1.0f}));
    const quat scaled_axis = quat::from_axis_angle(vec3{0.0f, 3.0f, 0.0f}, radians(90.0f));
    CHECK(qsame_rotation(scaled_axis, yaw90));
    const quat pitch180 = quat::from_axis_angle(vec3{1.0f, 0.0f, 0.0f}, kPi);
    CHECK(veq3(pitch180.rotate(vec3{0.0f, 1.0f, 0.0f}), {0.0f, -1.0f, 0.0f}));
    CHECK(veq3(pitch180.rotate(vec3{0.0f, 0.0f, 1.0f}), {0.0f, 0.0f, -1.0f}));
    CHECK((veq3(quat::identity().rotate(vec3{1.0f, 2.0f, 3.0f}), {1.0f, 2.0f, 3.0f})));

    const quat euler_yaw = quat::from_euler_yxz(radians(90.0f), 0.0f, 0.0f);
    CHECK(qsame_rotation(euler_yaw, yaw90));
    const quat euler_pitch = quat::from_euler_yxz(0.0f, radians(90.0f), 0.0f);
    CHECK(veq3(euler_pitch.rotate(vec3{0.0f, 0.0f, -1.0f}), {0.0f, 1.0f, 0.0f}));
    const quat euler_combo = quat::from_euler_yxz(radians(90.0f), radians(45.0f), 0.0f);
    const float diag = 0.70710678f;
    CHECK(veq3(euler_combo.rotate(vec3{0.0f, 0.0f, -1.0f}), {-diag, diag, 0.0f}));
    const quat manual = quat::from_axis_angle(vec3{0.0f, 1.0f, 0.0f}, radians(30.0f)) *
                        quat::from_axis_angle(vec3{1.0f, 0.0f, 0.0f}, radians(-20.0f)) *
                        quat::from_axis_angle(vec3{0.0f, 0.0f, 1.0f}, radians(10.0f));
    const quat euler_manual = quat::from_euler_yxz(radians(30.0f), radians(-20.0f), radians(10.0f));
    CHECK(qsame_rotation(euler_manual, manual));
    CHECK(qeq(normalize(quat{0.0f, 0.0f, 0.0f, 0.0f}), quat::identity()));
}

TEST_CASE("quat from_mat4 covers every Shepperd branch") {
    const float inv_sqrt3 = 0.57735027f;
    const quat cases[] = {
        quat::identity(),
        quat::from_axis_angle(vec3{0.0f, 1.0f, 0.0f}, radians(30.0f)),
        quat{1.0f, 0.0f, 0.0f, 0.0f},
        quat{0.0f, 1.0f, 0.0f, 0.0f},
        quat{0.0f, 0.0f, 1.0f, 0.0f},
        quat{inv_sqrt3, inv_sqrt3, inv_sqrt3, 0.0f},
        quat::from_axis_angle(normalize(vec3{1.0f, 2.0f, 3.0f}), radians(140.0f)),
        quat::from_axis_angle(normalize(vec3{-2.0f, 1.0f, 0.5f}), radians(-75.0f)),
    };
    const vec3 probe{0.3f, -0.7f, 1.1f};
    for (const quat& original : cases) {
        const quat recovered = quat::from_mat4(original.to_mat4());
        CHECK(qsame_rotation(recovered, original));
        CHECK(meq(recovered.to_mat4(), original.to_mat4(), 1.0e-3f));
        CHECK(veq3(recovered.rotate(probe), original.rotate(probe), 1.0e-3f));
    }
}

TEST_CASE("quat inverse nlerp and slerp") {
    const quat q = quat::from_axis_angle(normalize(vec3{1.0f, 2.0f, 3.0f}), radians(63.0f));
    const quat inv = inverse(q);
    CHECK(qsame_rotation(q * inv, quat::identity()));
    CHECK(veq3(inv.rotate(q.rotate(vec3{1.0f, -2.0f, 0.5f})), {1.0f, -2.0f, 0.5f}, 1.0e-3f));
    CHECK(qeq(inverse(quat{0.0f, 0.0f, 0.0f, 0.0f}), quat::identity()));
    CHECK(qeq(q.conjugate(), quat{-q.x, -q.y, -q.z, q.w}));

    const quat a = quat::identity();
    const quat b = quat::from_axis_angle(vec3{0.0f, 1.0f, 0.0f}, radians(90.0f));
    CHECK(qsame_rotation(nlerp(a, b, 0.0f), a));
    CHECK(qsame_rotation(nlerp(a, b, 1.0f), b));
    const float diag = 0.70710678f;
    CHECK(veq3(nlerp(a, b, 0.5f).rotate(vec3{1.0f, 0.0f, 0.0f}), {diag, 0.0f, -diag}, 1.0e-3f));
    const quat nlerped = nlerp(a, b, 0.37f);
    CHECK(feq(dot(nlerped, nlerped), 1.0f, 1.0e-3f));

    CHECK(qsame_rotation(slerp(a, b, 0.0f), a));
    CHECK(qsame_rotation(slerp(a, b, 1.0f), b));
    CHECK(veq3(slerp(a, b, 0.5f).rotate(vec3{1.0f, 0.0f, 0.0f}), {diag, 0.0f, -diag}, 1.0e-3f));
    CHECK(feq(dot(normalize(slerp(a, b, 0.25f)), normalize(slerp(a, b, 0.25f))), 1.0f, 1.0e-3f));

    const quat negated{-q.x, -q.y, -q.z, -q.w};
    for (const float t : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        CHECK(qsame_rotation(slerp(q, negated, t), q));
        CHECK(feq(dot(slerp(q, negated, t), q), 1.0f, 1.0e-3f));
    }
    CHECK(feq(dot(nlerp(q, negated, 0.5f), q), 1.0f, 1.0e-3f));

    const quat near_b = quat::from_axis_angle(vec3{0.0f, 1.0f, 0.0f}, radians(0.2f));
    const quat near_mid = slerp(a, near_b, 0.5f);
    CHECK(feq(dot(near_mid, near_mid), 1.0f, 1.0e-3f));
    CHECK(veq3(near_mid.rotate(vec3{0.0f, 0.0f, -1.0f}), {-0.00174533f, 0.0f, -0.99999848f},
               1.0e-3f));
}

TEST_CASE("mat4 algebra transpose inverse determinant and normal matrix") {
    const quat rot = quat::from_axis_angle(normalize(vec3{1.0f, 1.0f, 0.0f}), radians(37.0f));
    const mat4 m_a = mat4::trs(vec3{1.0f, 2.0f, 3.0f}, rot, vec3{2.0f, 3.0f, 4.0f});
    const mat4 m_b = mat4::trs(vec3{-2.0f, 0.5f, 1.0f},
                               quat::from_axis_angle(vec3{0.0f, 0.0f, 1.0f}, radians(20.0f)),
                               vec3{1.0f, 1.0f, 1.0f});
    const mat4 m_c = mat4::translation(vec3{0.25f, -1.0f, 2.0f});
    CHECK(meq((m_a * m_b) * m_c, m_a * (m_b * m_c), 1.0e-3f));
    CHECK(meq(transpose(transpose(m_a)), m_a, 1.0e-3f));
    const mat4 transposed = transpose(mat4::translation(vec3{1.0f, 2.0f, 3.0f}));
    CHECK(feq(transposed.col[0].w, 1.0f));
    CHECK(feq(transposed.col[3].x, 0.0f));

    mat4 inverse_out;
    REQUIRE(try_inverse(m_a, inverse_out));
    CHECK(meq(m_a * inverse_out, mat4::identity(), 1.0e-3f));
    CHECK(meq(inverse_out * m_a, mat4::identity(), 1.0e-3f));
    CHECK(meq(inverse(m_a), inverse_out, 1.0e-3f));
    CHECK_FALSE(try_inverse(mat4::scale(vec3{0.0f, 1.0f, 1.0f}), inverse_out));

    CHECK(feq(determinant(mat4::identity()), 1.0f));
    CHECK(feq(determinant(mat4::scale(vec3{2.0f, 3.0f, 4.0f})), 24.0f));
    CHECK(feq(determinant(m_a), 24.0f, 1.0e-3f));
    CHECK(feq(determinant(mat4::scale(vec3{-1.0f, 2.0f, 3.0f})), -6.0f));

    const mat4 non_uniform = mat4::trs(
        vec3{0.0f, 0.0f, 0.0f}, quat::from_axis_angle(vec3{0.0f, 1.0f, 0.0f}, radians(90.0f)),
        vec3{2.0f, 1.0f, 1.0f});
    const mat3x4_std140 normals = normal_matrix_std140(non_uniform);
    CHECK(veq4(normals.col[0], {0.0f, 0.0f, -0.5f, 0.0f}, 1.0e-4f));
    CHECK(veq4(normals.col[1], {0.0f, 1.0f, 0.0f, 0.0f}, 1.0e-4f));
    CHECK(veq4(normals.col[2], {1.0f, 0.0f, 0.0f, 0.0f}, 1.0e-4f));
    const mat3x4_std140 diag_normals = normal_matrix_std140(mat4::scale(vec3{2.0f, 4.0f, 1.0f}));
    CHECK(veq4(diag_normals.col[0], {0.5f, 0.0f, 0.0f, 0.0f}));
    CHECK(veq4(diag_normals.col[1], {0.0f, 0.25f, 0.0f, 0.0f}));
    CHECK(veq4(diag_normals.col[2], {0.0f, 0.0f, 1.0f, 0.0f}));
}

TEST_CASE("mat4 inverse_rigid for rigid transforms") {
    const quat rot = quat::from_axis_angle(normalize(vec3{1.0f, 1.0f, 0.0f}), radians(37.0f));
    const mat4 rigid = mat4::trs(vec3{3.0f, -1.0f, 2.0f}, rot, vec3{1.0f, 1.0f, 1.0f});
    CHECK(meq(inverse_rigid(rigid) * rigid, mat4::identity(), 1.0e-3f));
    CHECK(meq(rigid * inverse_rigid(rigid), mat4::identity(), 1.0e-3f));
    const vec3 point{0.7f, -1.2f, 2.0f};
    CHECK(
        veq3(transform_point(inverse_rigid(rigid), transform_point(rigid, point)), point, 1.0e-3f));
}

TEST_CASE("mat4 constructors and point/direction transforms") {
    const mat4 trs = mat4::trs(vec3{1.0f, 2.0f, 3.0f},
                               quat::from_axis_angle(vec3{0.0f, 1.0f, 0.0f}, radians(90.0f)),
                               vec3{2.0f, 3.0f, 4.0f});
    CHECK(veq3(transform_point(trs, vec3{1.0f, 0.0f, 0.0f}), {1.0f, 2.0f, 1.0f}, 1.0e-3f));
    CHECK(veq3(transform_direction(trs, vec3{1.0f, 0.0f, 0.0f}), {0.0f, 0.0f, -2.0f}, 1.0e-3f));
    CHECK(veq3(transform_point(mat4::identity(), vec3{1.0f, 2.0f, 3.0f}), {1.0f, 2.0f, 3.0f}));

    const vec4 rx = mat4::rotation_x(radians(90.0f)) * vec4{0.0f, 1.0f, 0.0f, 1.0f};
    CHECK(veq3(rx.xyz(), {0.0f, 0.0f, 1.0f}, 1.0e-3f));
    const vec4 rz = mat4::rotation_z(radians(90.0f)) * vec4{1.0f, 0.0f, 0.0f, 1.0f};
    CHECK(veq3(rz.xyz(), {0.0f, 1.0f, 0.0f}, 1.0e-3f));
    const vec4 ry = mat4::rotation_axis_angle(vec3{0.0f, 1.0f, 0.0f}, radians(90.0f)) *
                    vec4{1.0f, 0.0f, 0.0f, 1.0f};
    CHECK(veq3(ry.xyz(), {0.0f, 0.0f, -1.0f}, 1.0e-3f));

    const mat4 view = mat4::look_at(vec3{0.0f, 0.0f, 5.0f}, vec3{0.0f, 0.0f, 0.0f});
    CHECK(veq3(transform_point(view, vec3{0.0f, 0.0f, 5.0f}), {0.0f, 0.0f, 0.0f}, 1.0e-3f));
    CHECK(veq3(transform_point(view, vec3{0.0f, 0.0f, 0.0f}), {0.0f, 0.0f, -5.0f}, 1.0e-3f));
    CHECK(veq3(transform_point(view, vec3{1.0f, 0.0f, 5.0f}), {1.0f, 0.0f, 0.0f}, 1.0e-3f));

    const mat3 identity3 = mat3::identity();
    CHECK(veq3(identity3 * vec3{1.0f, 2.0f, 3.0f}, {1.0f, 2.0f, 3.0f}));
    CHECK(veq3(transpose(identity3) * vec3{1.0f, 2.0f, 3.0f}, {1.0f, 2.0f, 3.0f}));
    const mat3 product = mat3::identity() * mat3::identity();
    CHECK(veq3(product * vec3{4.0f, 5.0f, 6.0f}, {4.0f, 5.0f, 6.0f}));
}

TEST_CASE("Vulkan perspective projections map depth and invert Y") {
    const float near_z = 0.1f;
    const float far_z = 10.0f;
    const mat4 standard = mat4::perspective_vk(radians(90.0f), 1.0f, near_z, far_z);
    CHECK(feq(project_ndc(standard, vec3{0.0f, 0.0f, -near_z}).z, 0.0f, 1.0e-4f));
    CHECK(feq(project_ndc(standard, vec3{0.0f, 0.0f, -far_z}).z, 1.0f, 1.0e-4f));
    CHECK(feq(project_ndc(standard, vec3{0.0f, 1.0f, -1.0f}).y, -1.0f, 1.0e-3f));
    CHECK(feq(project_ndc(standard, vec3{1.0f, 0.0f, -1.0f}).x, 1.0f, 1.0e-3f));
    CHECK(feq(project_ndc(standard, vec3{0.0f, -1.0f, -1.0f}).y, 1.0f, 1.0e-3f));

    const mat4 reverse = mat4::perspective_reverse_z_vk(radians(90.0f), 1.0f, near_z, far_z);
    CHECK(feq(project_ndc(reverse, vec3{0.0f, 0.0f, -near_z}).z, 1.0f, 1.0e-4f));
    CHECK(feq(project_ndc(reverse, vec3{0.0f, 0.0f, -far_z}).z, 0.0f, 1.0e-4f));
    CHECK(feq(project_ndc(reverse, vec3{0.0f, 1.0f, -1.0f}).y, -1.0f, 1.0e-3f));

    const mat4 infinite = mat4::perspective_infinite_reverse_z_vk(radians(90.0f), 1.0f, near_z);
    CHECK(feq(project_ndc(infinite, vec3{0.0f, 0.0f, -near_z}).z, 1.0f, 1.0e-4f));
    CHECK(feq(project_ndc(infinite, vec3{0.0f, 0.0f, -1000.0f * near_z}).z, 0.001f, 1.0e-5f));
    CHECK(feq(project_ndc(infinite, vec3{0.0f, 1.0f, -1.0f}).y, -1.0f, 1.0e-3f));
    CHECK(project_ndc(infinite, vec3{0.0f, 0.0f, -100000.0f}).z > 0.0f);
}

TEST_CASE("Vulkan orthographic projections map boundaries exactly") {
    const mat4 standard = mat4::orthographic_vk(-2.0f, 2.0f, -1.0f, 1.0f, 0.1f, 10.0f);
    CHECK(feq(project_ndc(standard, vec3{-2.0f, 0.0f, -5.0f}).x, -1.0f));
    CHECK(feq(project_ndc(standard, vec3{2.0f, 0.0f, -5.0f}).x, 1.0f));
    CHECK(feq(project_ndc(standard, vec3{0.0f, 1.0f, -5.0f}).y, -1.0f));
    CHECK(feq(project_ndc(standard, vec3{0.0f, -1.0f, -5.0f}).y, 1.0f));
    CHECK(feq(project_ndc(standard, vec3{0.0f, 0.0f, -0.1f}).z, 0.0f));
    CHECK(feq(project_ndc(standard, vec3{0.0f, 0.0f, -10.0f}).z, 1.0f));

    const mat4 reverse = mat4::orthographic_reverse_z_vk(-2.0f, 2.0f, -1.0f, 1.0f, 0.1f, 10.0f);
    CHECK(feq(project_ndc(reverse, vec3{-2.0f, 1.0f, -5.0f}).x, -1.0f));
    CHECK(feq(project_ndc(reverse, vec3{0.0f, 1.0f, -5.0f}).y, -1.0f));
    CHECK(feq(project_ndc(reverse, vec3{0.0f, -1.0f, -5.0f}).y, 1.0f));
    CHECK(feq(project_ndc(reverse, vec3{0.0f, 0.0f, -0.1f}).z, 1.0f));
    CHECK(feq(project_ndc(reverse, vec3{0.0f, 0.0f, -10.0f}).z, 0.0f));
}

TEST_CASE("frustum extraction for standard Vulkan depth range") {
    const mat4 view = mat4::look_at(vec3{0.0f, 0.0f, 0.0f}, vec3{0.0f, 0.0f, -1.0f});
    const mat4 proj = mat4::perspective_vk(radians(90.0f), 1.0f, 0.1f, 10.0f);
    const Frustum frustum = Frustum::from_view_proj_vk(proj * view);
    CHECK(all_finite(frustum));
    CHECK(frustum.contains_point(vec3{0.0f, 0.0f, -1.0f}));
    CHECK(frustum.contains_point(vec3{0.0f, 0.0f, -9.9f}));
    CHECK_FALSE(frustum.contains_point(vec3{0.0f, 0.0f, 1.0f}));
    CHECK_FALSE(frustum.contains_point(vec3{0.0f, 0.0f, -20.0f}));
    CHECK_FALSE(frustum.contains_point(vec3{10.0f, 0.0f, -1.0f}));
    CHECK_FALSE(frustum.contains_point(vec3{0.0f, 0.0f, -0.01f}));

    CHECK(frustum.intersects_sphere(Sphere{vec3{0.0f, 0.0f, -5.0f}, 1.0f}));
    CHECK(frustum.intersects_sphere(Sphere{vec3{5.5f, 0.0f, -5.0f}, 1.0f}));
    CHECK_FALSE(frustum.intersects_sphere(Sphere{vec3{10.0f, 0.0f, -5.0f}, 1.0f}));
    CHECK_FALSE(frustum.intersects_sphere(Sphere{vec3{0.0f, 0.0f, 5.0f}, 1.0f}));

    CHECK(frustum.intersects_aabb(
        AABB::from_center_extents(vec3{0.0f, 0.0f, -5.0f}, vec3{1.0f, 1.0f, 1.0f})));
    CHECK_FALSE(frustum.intersects_aabb(
        AABB::from_center_extents(vec3{10.0f, 0.0f, -5.0f}, vec3{1.0f, 1.0f, 1.0f})));
}

TEST_CASE("frustum extraction for infinite reverse-Z has no far-plane NaNs") {
    const mat4 view = mat4::look_at(vec3{0.0f, 0.0f, 0.0f}, vec3{0.0f, 0.0f, -1.0f});
    const mat4 proj = mat4::perspective_infinite_reverse_z_vk(radians(90.0f), 1.0f, 0.1f);
    const Frustum frustum = Frustum::from_view_proj_reverse_z_vk(proj * view);
    CHECK(all_finite(frustum));
    CHECK(frustum.contains_point(vec3{0.0f, 0.0f, -1.0f}));
    CHECK(frustum.contains_point(vec3{0.0f, 0.0f, -1000.0f}));
    CHECK_FALSE(frustum.contains_point(vec3{0.0f, 0.0f, -0.01f}));
    CHECK_FALSE(frustum.contains_point(vec3{0.0f, 0.0f, 1.0f}));
    CHECK_FALSE(frustum.contains_point(vec3{5000.0f, 0.0f, -1000.0f}));

    CHECK(frustum.intersects_sphere(Sphere{vec3{0.0f, 0.0f, -500.0f}, 1.0f}));
    CHECK_FALSE(frustum.intersects_sphere(Sphere{vec3{0.0f, 0.0f, 5.0f}, 1.0f}));
    CHECK(frustum.intersects_aabb(
        AABB::from_center_extents(vec3{0.0f, 0.0f, -500.0f}, vec3{1.0f, 1.0f, 1.0f})));
    const Plane degenerate = Plane{vec4{0.0f, 0.0f, 0.0f, 1.0f}}.normalized();
    CHECK(feq(degenerate.signed_distance(vec3{123.0f, -456.0f, 789.0f}), 1.0f));
}

TEST_CASE("ray-sphere analytical intersections") {
    float t = -1.0f;
    const Sphere sphere{vec3{0.0f, 0.0f, 0.0f}, 1.0f};
    CHECK(intersect_ray_sphere(Ray{vec3{0.0f, 0.0f, 5.0f}, vec3{0.0f, 0.0f, -1.0f}}, sphere, t));
    CHECK(feq(t, 4.0f));
    CHECK_FALSE(
        intersect_ray_sphere(Ray{vec3{5.0f, 0.0f, 5.0f}, vec3{0.0f, 0.0f, -1.0f}}, sphere, t));
    CHECK_FALSE(
        intersect_ray_sphere(Ray{vec3{0.0f, 0.0f, -5.0f}, vec3{0.0f, 0.0f, -1.0f}}, sphere, t));
    CHECK(intersect_ray_sphere(Ray{vec3{0.0f, 0.0f, 0.0f}, vec3{0.0f, 0.0f, -1.0f}}, sphere, t));
    CHECK(feq(t, 0.0f));
    CHECK(intersect_ray_sphere(Ray{vec3{-5.0f, 1.0f, 0.0f}, vec3{1.0f, 0.0f, 0.0f}}, sphere, t));
    CHECK(feq(t, 5.0f));
    CHECK(veq3(Ray{vec3{1.0f, 2.0f, 3.0f}, vec3{0.0f, 0.0f, -1.0f}}.at(2.0f), {1.0f, 2.0f, 1.0f}));
}

TEST_CASE("ray-capsule analytical intersections") {
    const Capsule capsule{vec3{0.0f, -1.0f, 0.0f}, vec3{0.0f, 1.0f, 0.0f}, 0.5f};
    float t = -1.0f;
    CHECK(intersect_ray_capsule(Ray{vec3{5.0f, 0.0f, 0.0f}, vec3{-1.0f, 0.0f, 0.0f}}, capsule, t));
    CHECK(feq(t, 4.5f));
    CHECK(intersect_ray_capsule(Ray{vec3{0.0f, 5.0f, 0.0f}, vec3{0.0f, -1.0f, 0.0f}}, capsule, t));
    CHECK(feq(t, 3.5f));
    CHECK(intersect_ray_capsule(Ray{vec3{0.0f, -5.0f, 0.0f}, vec3{0.0f, 1.0f, 0.0f}}, capsule, t));
    CHECK(feq(t, 3.5f));
    CHECK(intersect_ray_capsule(Ray{vec3{5.0f, 1.4f, 0.0f}, vec3{-1.0f, 0.0f, 0.0f}}, capsule, t));
    CHECK(feq(t, 4.7f, 1.0e-3f));
    CHECK_FALSE(
        intersect_ray_capsule(Ray{vec3{5.0f, 2.0f, 0.0f}, vec3{-1.0f, 0.0f, 0.0f}}, capsule, t));
    CHECK(intersect_ray_capsule(Ray{vec3{0.0f, 0.0f, 0.0f}, vec3{0.0f, 0.0f, -1.0f}}, capsule, t));
    CHECK(feq(t, 0.0f));

    const Capsule degenerate{vec3{0.0f, 0.0f, 0.0f}, vec3{0.0f, 0.0f, 0.0f}, 1.0f};
    CHECK(
        intersect_ray_capsule(Ray{vec3{0.0f, 0.0f, 5.0f}, vec3{0.0f, 0.0f, -1.0f}}, degenerate, t));
    CHECK(feq(t, 4.0f));
}

TEST_CASE("ray-AABB slab intersections including zero-direction rays") {
    const AABB box{vec3{-1.0f, -1.0f, -1.0f}, vec3{1.0f, 1.0f, 1.0f}};
    float t_min = -1.0f;
    float t_max = -1.0f;
    CHECK(intersect_ray_aabb(Ray{vec3{0.0f, 0.0f, -5.0f}, vec3{0.0f, 0.0f, 1.0f}}, box, t_min,
                             t_max));
    CHECK(feq(t_min, 4.0f));
    CHECK(feq(t_max, 6.0f));
    CHECK_FALSE(intersect_ray_aabb(Ray{vec3{5.0f, 0.0f, -5.0f}, vec3{0.0f, 0.0f, 1.0f}}, box, t_min,
                                   t_max));
    CHECK_FALSE(intersect_ray_aabb(Ray{vec3{0.0f, 5.0f, -5.0f}, vec3{0.0f, 0.0f, 1.0f}}, box, t_min,
                                   t_max));
    CHECK_FALSE(
        intersect_ray_aabb(Ray{vec3{0.0f, 0.0f, 5.0f}, vec3{0.0f, 0.0f, 1.0f}}, box, t_min, t_max));
    CHECK(intersect_ray_aabb(Ray{vec3{-5.0f, 0.5f, 0.0f}, vec3{1.0f, 0.0f, 0.0f}}, box, t_min,
                             t_max));
    CHECK(feq(t_min, 4.0f));
    CHECK(
        intersect_ray_aabb(Ray{vec3{0.0f, 0.0f, 0.0f}, vec3{1.0f, 0.0f, 0.0f}}, box, t_min, t_max));
    CHECK(feq(t_min, 0.0f));
    CHECK(feq(t_max, 1.0f));
}

TEST_CASE("ray-triangle intersections with barycentrics and backface culling") {
    const vec3 v0{-1.0f, -1.0f, 0.0f};
    const vec3 v1{1.0f, -1.0f, 0.0f};
    const vec3 v2{0.0f, 1.0f, 0.0f};
    float t = -1.0f;
    float u = -1.0f;
    float v = -1.0f;
    const Ray front{vec3{0.0f, 0.0f, 5.0f}, vec3{0.0f, 0.0f, -1.0f}};
    CHECK(intersect_ray_triangle(front, v0, v1, v2, t, u, v));
    CHECK(feq(t, 5.0f));
    CHECK(feq(u, 0.25f, 1.0e-3f));
    CHECK(feq(v, 0.5f, 1.0e-3f));
    CHECK(intersect_ray_triangle(front, v0, v1, v2, t, u, v, true));

    const Ray back{vec3{0.0f, 0.0f, -5.0f}, vec3{0.0f, 0.0f, 1.0f}};
    CHECK(intersect_ray_triangle(back, v0, v1, v2, t, u, v, false));
    CHECK(feq(t, 5.0f));
    CHECK_FALSE(intersect_ray_triangle(back, v0, v1, v2, t, u, v, true));
    CHECK_FALSE(intersect_ray_triangle(Ray{vec3{5.0f, 5.0f, 5.0f}, vec3{0.0f, 0.0f, -1.0f}}, v0, v1,
                                       v2, t, u, v));
    CHECK_FALSE(intersect_ray_triangle(Ray{vec3{0.0f, 0.0f, 5.0f}, vec3{1.0f, 0.0f, 0.0f}}, v0, v1,
                                       v2, t, u, v));
}

TEST_CASE("AABB bounds helpers") {
    AABB box = AABB::empty();
    CHECK_FALSE(box.valid());
    box.expand(vec3{-1.0f, 2.0f, 0.0f});
    box.expand(vec3{3.0f, -1.0f, 4.0f});
    CHECK(box.valid());
    CHECK(veq3(box.min, {-1.0f, -1.0f, 0.0f}));
    CHECK(veq3(box.max, {3.0f, 2.0f, 4.0f}));
    CHECK(veq3(box.center(), {1.0f, 0.5f, 2.0f}));
    CHECK(veq3(box.extents(), {2.0f, 1.5f, 2.0f}));
    CHECK(veq3(box.size(), {4.0f, 3.0f, 4.0f}));
    CHECK(box.contains(vec3{1.0f, 0.5f, 2.0f}));
    CHECK_FALSE(box.contains(vec3{5.0f, 0.0f, 0.0f}));
    const AABB other = AABB::from_center_extents(vec3{3.0f, 0.5f, 2.0f}, vec3{0.5f, 0.5f, 0.5f});
    CHECK(box.intersects(other));
    box.merge(other);
    CHECK(feq(box.max.x, 3.5f));
    const AABB moved = AABB::from_center_extents(vec3{0.0f, 0.0f, 0.0f}, vec3{1.0f, 1.0f, 1.0f})
                           .transformed(mat4::translation(vec3{5.0f, 0.0f, 0.0f}));
    CHECK(veq3(moved.center(), {5.0f, 0.0f, 0.0f}));
    CHECK(veq3(moved.extents(), {1.0f, 1.0f, 1.0f}));
}

TEST_CASE("sRGB transfer functions round-trip and preserve alpha") {
    CHECK(feq(srgb_to_linear(0.0f), 0.0f));
    CHECK(feq(srgb_to_linear(1.0f), 1.0f));
    CHECK(feq(srgb_to_linear(0.5f), 0.21404114f, 1.0e-5f));
    CHECK(feq(srgb_to_linear(1.5f), 1.0f));
    CHECK(feq(srgb_to_linear(-0.25f), 0.0f));
    for (const float value : {0.0f, 0.02f, 0.04045f, 0.25f, 0.5f, 0.75f, 0.9f, 1.0f}) {
        CHECK(feq(linear_to_srgb(srgb_to_linear(value)), value, 1.0e-4f));
    }
    const vec3 rgb{0.2f, 0.5f, 0.8f};
    CHECK(veq3(linear_to_srgb(srgb_to_linear(rgb)), rgb, 1.0e-4f));
    const vec4 rgba = srgb_to_linear(vec4{0.5f, 0.5f, 0.5f, 0.25f});
    CHECK(feq(rgba.w, 0.25f));
    CHECK(feq(luminance(vec3{1.0f, 1.0f, 1.0f}), 1.0f, 1.0e-5f));
    CHECK(veq3(aces_tonemap_approx(vec3{0.0f, 0.0f, 0.0f}), {0.0f, 0.0f, 0.0f}, 1.0e-5f));
    CHECK(feq(aces_tonemap_approx(vec3{1.0f, 1.0f, 1.0f}).x, 0.80379747f, 1.0e-5f));
}

TEST_CASE("UNORM8x4 packing round-trips") {
    CHECK(pack_unorm8x4(vec4{1.0f, 0.0f, 0.0f, 1.0f}) == 0xFF0000FFu);
    CHECK(pack_unorm8x4(vec4{1.0f, 0.5f, 0.0f, 1.0f}) == 0xFF0080FFu);
    CHECK(pack_unorm8x4(vec4{2.0f, -1.0f, 0.0f, 1.0f}) == 0xFF0000FFu);
    CHECK(veq4(unpack_unorm8x4(0xFF0000FFu), {1.0f, 0.0f, 0.0f, 1.0f}));
    const vec4 color{0.25f, 0.5f, 0.75f, 1.0f};
    const vec4 restored = unpack_unorm8x4(pack_unorm8x4(color));
    const float tolerance = 1.0f / 255.0f + 1.0e-5f;
    CHECK(veq4(restored, color, tolerance));
}

TEST_CASE("Halton sequences and TAA jitter stay in bounds") {
    CHECK(veq2(halton_2_3(0u), {0.5f, 1.0f / 3.0f}, 1.0e-5f));
    CHECK(veq2(halton_2_3(1u), {0.25f, 2.0f / 3.0f}, 1.0e-5f));
    bool halton_in_range = true;
    for (std::uint32_t frame = 0; frame < 128u; ++frame) {
        const vec2 sample = halton_2_3(frame);
        halton_in_range = halton_in_range && sample.x >= 0.0f && sample.x < 1.0f &&
                          sample.y >= 0.0f && sample.y < 1.0f;
    }
    CHECK(halton_in_range);

    bool jitter_in_bounds = true;
    for (std::uint32_t frame = 0; frame < 128u; ++frame) {
        const vec2 jitter = taa_jitter_ndc(frame, 1920u, 1080u);
        jitter_in_bounds = jitter_in_bounds && std::fabs(jitter.x) <= 1.0f / 1920.0f &&
                           std::fabs(jitter.y) <= 1.0f / 1080.0f;
    }
    CHECK(jitter_in_bounds);
    CHECK(veq2(taa_jitter_ndc(3u, 0u, 1080u), {0.0f, 0.0f}));
    CHECK(veq2(taa_jitter_ndc(3u, 1920u, 0u), {0.0f, 0.0f}));

    const mat4 proj = mat4::perspective_infinite_reverse_z_vk(radians(90.0f), 1.0f, 0.1f);
    const vec3 point{0.3f, 0.2f, -2.0f};
    const vec3 before = project_ndc(proj, point);
    const vec2 jitter{0.001f, -0.002f};
    const vec3 after = project_ndc(apply_taa_jitter_vk(proj, jitter), point);
    CHECK(feq(after.x - before.x, jitter.x, 1.0e-5f));
    CHECK(feq(after.y - before.y, jitter.y, 1.0e-5f));
    CHECK(feq(after.z, before.z, 1.0e-5f));
}

TEST_CASE("GPU layout static guarantees hold at runtime") {
    CHECK(sizeof(vec2) == std::size_t{8});
    CHECK(sizeof(vec3) == std::size_t{12});
    CHECK(sizeof(vec4) == std::size_t{16});
    CHECK(sizeof(quat) == std::size_t{16});
    CHECK(sizeof(mat3x4_std140) == std::size_t{48});
    CHECK(sizeof(mat4) == std::size_t{64});
    CHECK(std::numeric_limits<float>::is_iec559);
}
