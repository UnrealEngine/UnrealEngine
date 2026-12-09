// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "tdm/Ang.h"
#include "tdm/Computations.h"
#include "tdm/CoordSys.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cmath>
#include <limits>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace tdm {

namespace affine {

template<dim_t L, typename T>
TDM_FORCE_INLINE mat<L, L, T> scale(const vec<L, T>& factors) {
    return mat<L, L, T>::diagonal(factors);
}

template<dim_t L, typename T>
TDM_FORCE_INLINE mat<L, L, T> scale(const mat<L, L, T>& m, const vec<L, T>& factors) {
    return m * scale(factors);
}

template<dim_t L, typename T>
TDM_FORCE_INLINE mat<L, L, T> scale(T factor) {
    return scale(vec<L, T>{factor});
}

template<dim_t L, typename T>
TDM_FORCE_INLINE mat<L, L, T> scale(const mat<L, L, T>& m, T factor) {
    return scale(m, vec<L, T>{factor});
}

}  // namespace affine

namespace impl {

template<typename T>
TDM_INLINE mat3<T> rotx(rad<T> x, rot_dir dir) {
    const T sx = impl::sin(x.value) * T{static_cast<typename element<T>::type>(dir)};
    const T cx = impl::cos(x.value);
    mat3<T> m = mat3<T>::identity();
    m(1, 1) = cx;
    m(1, 2) = sx;
    m(2, 1) = -sx;
    m(2, 2) = cx;
    return m;
}

template<typename T>
TDM_INLINE mat3<T> roty(rad<T> y, rot_dir dir) {
    const T sy = impl::sin(y.value) * T{static_cast<typename element<T>::type>(dir)};
    const T cy = impl::cos(y.value);
    mat3<T> m = mat3<T>::identity();
    m(0, 0) = cy;
    m(0, 2) = -sy;
    m(2, 0) = sy;
    m(2, 2) = cy;
    return m;
}

template<typename T>
TDM_INLINE mat3<T> rotz(rad<T> z, rot_dir dir) {
    const T sz = impl::sin(z.value) * T{static_cast<typename element<T>::type>(dir)};
    const T cz = impl::cos(z.value);
    mat3<T> m = mat3<T>::identity();
    m(0, 0) = cz;
    m(0, 1) = sz;
    m(1, 0) = -sz;
    m(1, 1) = cz;
    return m;
}

template<typename T, rot_seq order>
struct rot_mat;

template<typename T>
struct rot_mat<T, rot_seq::xyz> {
    TDM_FORCE_INLINE mat3<T> operator()(mat3<T> x, mat3<T> y, mat3<T> z) {
        return x * y * z;
    }
};

template<typename T>
struct rot_mat<T, rot_seq::xzy> {
    TDM_FORCE_INLINE mat3<T> operator()(mat3<T> x, mat3<T> y, mat3<T> z) {
        return x * z * y;
    }
};

template<typename T>
struct rot_mat<T, rot_seq::yxz> {
    TDM_FORCE_INLINE mat3<T> operator()(mat3<T> x, mat3<T> y, mat3<T> z) {
        return y * x * z;
    }
};

template<typename T>
struct rot_mat<T, rot_seq::yzx> {
    TDM_FORCE_INLINE mat3<T> operator()(mat3<T> x, mat3<T> y, mat3<T> z) {
        return y * z * x;
    }
};

template<typename T>
struct rot_mat<T, rot_seq::zxy> {
    TDM_FORCE_INLINE mat3<T> operator()(mat3<T> x, mat3<T> y, mat3<T> z) {
        return z * x * y;
    }
};

template<typename T>
struct rot_mat<T, rot_seq::zyx> {
    TDM_FORCE_INLINE mat3<T> operator()(mat3<T> x, mat3<T> y, mat3<T> z) {
        return z * y * x;
    }
};

template<typename T, rot_seq order>
TDM_INLINE mat3<T> euler_to_mat(const rad3<T>& euler, rot_sign signs) {
    const mat3<T> rx = rotx(euler[0], signs.x);
    const mat3<T> ry = roty(euler[1], signs.y);
    const mat3<T> rz = rotz(euler[2], signs.z);
    return rot_mat<T, order>()(rx, ry, rz);
}

// The gimbal lock of the Euler extractions: a middle sine within eight epsilon of a unit magnitude. At the lock a
// quaternion's sine term is its squared length to the sign, which normalize leaves within three epsilon of one, and
// its two products and their difference round once more; eight covers that budget with margin, where a bound an ulp
// under one sends an exact lock whose sine rounded short down the regular arm, whose atan2 pairs vanish there, to
// read noise for the roll. The lock arm's reading is off by the cosine of the middle angle, four root epsilon at the
// threshold (1.4e-3 in float, 6e-8 in double).
template<typename T>
TDM_FORCE_INLINE T gimbal_lock_threshold() {
    using E = typename element<T>::type;
    return T{static_cast<E>(1) - static_cast<E>(8) * std::numeric_limits<E>::epsilon()};
}

template<typename T, rot_seq order>
struct mat_to_euler;

// Row-major XYZ intrinsic (R = Rx * Ry * Rz):
template<typename T>
struct mat_to_euler<T, rot_seq::xyz> {
    TDM_FORCE_INLINE rad3<T> operator()(const mat3<T>& m, rot_sign signs) {
        using E = typename element<T>::type;
        const T zero = {};
        const T one{static_cast<E>(1)};
        const T half_pi = T{static_cast<E>(0.5)} * T{static_cast<E>(pi())};
        // R[0][2] = -sin(y)
        // R[1][2] = sin(x)*cos(y)
        // R[2][2] = cos(x)*cos(y)
        // R[0][0] = cos(y)*cos(z)
        // R[0][1] = cos(y)*sin(z)
        const T sy = m(0, 2);
        const auto normal = impl::abs(sy) < impl::gimbal_lock_threshold<T>();
        const auto below = sy < zero;
        const T angle_x = impl::atan2(impl::select(normal, m(1, 2), -m(2, 1)), impl::select(normal, m(2, 2), m(1, 1)));
        const T angle_y =
            impl::select(normal, impl::asin(impl::select(normal, -sy, zero)), impl::select(below, half_pi, -half_pi));
        const T angle_z = impl::atan2(impl::select(normal, m(0, 1), zero), impl::select(normal, m(0, 0), one));

        return rad3<T>{rad<T>{angle_x * T{static_cast<E>(signs.x)}},
                       rad<T>{angle_y * T{static_cast<E>(signs.y)}},
                       rad<T>{angle_z * T{static_cast<E>(signs.z)}}};
    }
};

// Row major XZY intrinsic (R = Rx * Rz * Ry)
template<typename T>
struct mat_to_euler<T, rot_seq::xzy> {
    TDM_FORCE_INLINE rad3<T> operator()(const mat3<T>& m, rot_sign signs) {
        using E = typename element<T>::type;
        const T zero = {};
        const T one{static_cast<E>(1)};
        const T half_pi = T{static_cast<E>(0.5)} * T{static_cast<E>(pi())};
        // R(0,1) = sin(z), gimbal lock when cos(z) = 0
        const T sz = m(0, 1);
        const auto normal = impl::abs(sz) < impl::gimbal_lock_threshold<T>();
        const auto below = sz < zero;
        const T outer = impl::atan2(impl::select(normal, -m(2, 1), m(2, 0)), impl::select(normal, m(1, 1), m(2, 2)));
        const T angle_x = impl::select(normal, outer, impl::select(below, -outer, outer));
        const T angle_y = impl::atan2(impl::select(normal, -m(0, 2), zero), impl::select(normal, m(0, 0), one));
        const T angle_z =
            impl::select(normal, impl::asin(impl::select(normal, sz, zero)), impl::select(below, -half_pi, half_pi));

        return rad3<T>{rad<T>{angle_x * T{static_cast<E>(signs.x)}},
                       rad<T>{angle_y * T{static_cast<E>(signs.y)}},
                       rad<T>{angle_z * T{static_cast<E>(signs.z)}}};
    }
};

// Row major YXZ intrinsic (R = Ry * Rx * Rz)
template<typename T>
struct mat_to_euler<T, rot_seq::yxz> {
    TDM_FORCE_INLINE rad3<T> operator()(const mat3<T>& m, rot_sign signs) {
        using E = typename element<T>::type;
        const T zero = {};
        const T one{static_cast<E>(1)};
        const T half_pi = T{static_cast<E>(0.5)} * T{static_cast<E>(pi())};
        // R(1,2) = sin(x), gimbal lock when cos(x) = 0
        // R(0,2) = -sy*cx, R(2,2) = cy*cx, so y = atan2(-R(0,2), R(2,2))
        // R(1,0) = -cx*sz, R(1,1) = cx*cz, so z = atan2(-R(1,0), R(1,1))
        const T sx = m(1, 2);
        const auto normal = impl::abs(sx) < impl::gimbal_lock_threshold<T>();
        const auto below = sx < zero;
        const T outer = impl::atan2(impl::select(normal, -m(0, 2), m(0, 1)), impl::select(normal, m(2, 2), m(0, 0)));
        const T angle_x =
            impl::select(normal, impl::asin(impl::select(normal, sx, zero)), impl::select(below, -half_pi, half_pi));
        const T angle_y = impl::select(normal, outer, impl::select(below, -outer, outer));
        const T angle_z = impl::atan2(impl::select(normal, -m(1, 0), zero), impl::select(normal, m(1, 1), one));

        return rad3<T>{rad<T>{angle_x * T{static_cast<E>(signs.x)}},
                       rad<T>{angle_y * T{static_cast<E>(signs.y)}},
                       rad<T>{angle_z * T{static_cast<E>(signs.z)}}};
    }
};

// Row major YZX intrinsic (R = Ry * Rz * Rx)
template<typename T>
struct mat_to_euler<T, rot_seq::yzx> {
    TDM_FORCE_INLINE rad3<T> operator()(const mat3<T>& m, rot_sign signs) {
        using E = typename element<T>::type;
        const T zero = {};
        const T one{static_cast<E>(1)};
        const T half_pi = T{static_cast<E>(0.5)} * T{static_cast<E>(pi())};
        // R(1,0) = -sin(z), gimbal lock when cos(z) = 0
        const T sz = m(1, 0);
        const auto normal = impl::abs(sz) < impl::gimbal_lock_threshold<T>();
        const auto below = sz < zero;
        const T angle_x = impl::atan2(impl::select(normal, m(1, 2), zero), impl::select(normal, m(1, 1), one));
        const T angle_y = impl::atan2(impl::select(normal, m(2, 0), -m(0, 2)), impl::select(normal, m(0, 0), m(2, 2)));
        const T angle_z =
            impl::select(normal, impl::asin(impl::select(normal, -sz, zero)), impl::select(below, half_pi, -half_pi));

        return rad3<T>{rad<T>{angle_x * T{static_cast<E>(signs.x)}},
                       rad<T>{angle_y * T{static_cast<E>(signs.y)}},
                       rad<T>{angle_z * T{static_cast<E>(signs.z)}}};
    }
};

// Row major ZXY intrinsic (R = Rz * Rx * Ry)
template<typename T>
struct mat_to_euler<T, rot_seq::zxy> {
    TDM_FORCE_INLINE rad3<T> operator()(const mat3<T>& m, rot_sign signs) {
        using E = typename element<T>::type;
        const T zero = {};
        const T one{static_cast<E>(1)};
        const T half_pi = T{static_cast<E>(0.5)} * T{static_cast<E>(pi())};
        // R(2,1) = -sin(x), gimbal lock when cos(x) = 0
        const T sx = m(2, 1);
        const auto normal = impl::abs(sx) < impl::gimbal_lock_threshold<T>();
        const auto below = sx < zero;
        const T outer = impl::atan2(impl::select(normal, m(0, 1), -m(0, 2)), impl::select(normal, m(1, 1), m(0, 0)));
        const T angle_x =
            impl::select(normal, impl::asin(impl::select(normal, -sx, zero)), impl::select(below, half_pi, -half_pi));
        const T angle_y = impl::atan2(impl::select(normal, m(2, 0), zero), impl::select(normal, m(2, 2), one));
        const T angle_z = impl::select(normal, outer, impl::select(below, -outer, outer));

        return rad3<T>{rad<T>{angle_x * T{static_cast<E>(signs.x)}},
                       rad<T>{angle_y * T{static_cast<E>(signs.y)}},
                       rad<T>{angle_z * T{static_cast<E>(signs.z)}}};
    }
};

// Row major ZYX intrinsic (R = Rz * Ry * Rx)
template<typename T>
struct mat_to_euler<T, rot_seq::zyx> {
    TDM_FORCE_INLINE rad3<T> operator()(const mat3<T>& m, rot_sign signs) {
        using E = typename element<T>::type;
        const T zero = {};
        const T one{static_cast<E>(1)};
        const T half_pi = T{static_cast<E>(0.5)} * T{static_cast<E>(pi())};
        // R(2,0) = sin(y), gimbal lock when cos(y) = 0
        const T sy = m(2, 0);
        const auto normal = impl::abs(sy) < impl::gimbal_lock_threshold<T>();
        const auto below = sy < zero;
        const T outer = impl::atan2(impl::select(normal, -m(2, 1), m(0, 1)), impl::select(normal, m(2, 2), m(1, 1)));
        const T angle_x = impl::select(normal, outer, impl::select(below, -outer, outer));
        const T angle_y =
            impl::select(normal, impl::asin(impl::select(normal, sy, zero)), impl::select(below, -half_pi, half_pi));
        const T angle_z = impl::atan2(impl::select(normal, -m(1, 0), zero), impl::select(normal, m(0, 0), one));

        return rad3<T>{rad<T>{angle_x * T{static_cast<E>(signs.x)}},
                       rad<T>{angle_y * T{static_cast<E>(signs.y)}},
                       rad<T>{angle_z * T{static_cast<E>(signs.z)}}};
    }
};

// The homogeneous matrix of a linear map: the map over the leading rows and columns, the rest the identity's.
template<dim_t L, typename T>
TDM_FORCE_INLINE mat<L + 1, L + 1, T> homogeneous(const mat<L, L, T>& linear) {
    mat<L + 1, L + 1, T> m = mat<L + 1, L + 1, T>::identity();
    for (dim_t ri = 0; ri < L; ++ri) {
        for (dim_t ci = 0; ci < L; ++ci) {
            m[ri][ci] = linear[ri][ci];
        }
    }
    return m;
}

}  // namespace impl

// Euler <-> rotation-matrix bridge under the row-vector convention:
// per-axis rotations composed in `seq` order, per-axis direction given by
// `signs` (negative means the sine terms are negated). mat2euler extracts
// the angles of a matrix built by the same convention.
template<rot_seq order, typename T>
TDM_FORCE_INLINE typename std::enable_if<is_scalar_element<T>::value && is_floating_point_element<T>::value, mat3<T>>::type
euler2mat(const rad3<T>& euler, rot_sign signs) {
    return impl::euler_to_mat<T, order>(euler, signs);
}

template<rot_seq order, typename T>
TDM_NOINLINE typename std::enable_if<!is_scalar_element<T>::value && is_floating_point_element<T>::value, mat3<T>>::type
euler2mat(const rad3<T>& euler, rot_sign signs) {
    return impl::euler_to_mat<T, order>(euler, signs);
}

template<typename T>
TDM_NOINLINE typename std::enable_if<is_floating_point_element<T>::value, mat3<T>>::type euler2mat(const rad3<T>& euler,
                                                                                                   rot_seq seq,
                                                                                                   rot_sign signs) {
    switch (seq) {
    case rot_seq::xyz:
        return euler2mat<rot_seq::xyz>(euler, signs);
    case rot_seq::xzy:
        return euler2mat<rot_seq::xzy>(euler, signs);
    case rot_seq::yxz:
        return euler2mat<rot_seq::yxz>(euler, signs);
    case rot_seq::yzx:
        return euler2mat<rot_seq::yzx>(euler, signs);
    case rot_seq::zxy:
        return euler2mat<rot_seq::zxy>(euler, signs);
    case rot_seq::zyx:
        return euler2mat<rot_seq::zyx>(euler, signs);
    }
    return mat3<T>{};
}

template<rot_seq order, typename T>
TDM_FORCE_INLINE typename std::enable_if<is_scalar_element<T>::value && is_floating_point_element<T>::value, rad3<T>>::type
mat2euler(const mat3<T>& m, rot_sign signs) {
    return impl::mat_to_euler<T, order>()(m, signs);
}

template<rot_seq order, typename T>
TDM_NOINLINE typename std::enable_if<!is_scalar_element<T>::value && is_floating_point_element<T>::value, rad3<T>>::type
mat2euler(const mat3<T>& m, rot_sign signs) {
    return impl::mat_to_euler<T, order>()(m, signs);
}

template<typename T>
TDM_NOINLINE typename std::enable_if<is_floating_point_element<T>::value, rad3<T>>::type mat2euler(const mat3<T>& m,
                                                                                                   rot_seq seq,
                                                                                                   rot_sign signs) {
    switch (seq) {
    case rot_seq::xyz:
        return mat2euler<rot_seq::xyz>(m, signs);
    case rot_seq::xzy:
        return mat2euler<rot_seq::xzy>(m, signs);
    case rot_seq::yxz:
        return mat2euler<rot_seq::yxz>(m, signs);
    case rot_seq::yzx:
        return mat2euler<rot_seq::yzx>(m, signs);
    case rot_seq::zxy:
        return mat2euler<rot_seq::zxy>(m, signs);
    case rot_seq::zyx:
        return mat2euler<rot_seq::zyx>(m, signs);
    }
    return rad3<T>{};
}

// Quaternion <-> rotation-matrix bridge under the row-vector convention: quat2mat is the matrix (v * M) of a unit
// quaternion - euler2mat of the quaternion's own Euler reading, so a quaternion carries its direction and the rotate
// over one takes no rot_dir - and mat2quat the quaternion of a proper orthonormal matrix - unit to rounding, not
// normalized, with the component the branch is taken on positive, so q and -q read back as the one of them with
// that component positive. The branch on the largest diagonal term keeps every division well conditioned, a half
// turn and a gimbal pose included; a matrix that is not a rotation is outside the contract.
template<typename T>
TDM_INLINE mat3<T> quat2mat(const quat<T>& q) {
    using E = typename element<T>::type;
    const T one{static_cast<E>(1)};
    const T two{static_cast<E>(2)};
    const T xx = q.x * q.x;
    const T yy = q.y * q.y;
    const T zz = q.z * q.z;
    const T xy = q.x * q.y;
    const T xz = q.x * q.z;
    const T yz = q.y * q.z;
    const T wx = q.w * q.x;
    const T wy = q.w * q.y;
    const T wz = q.w * q.z;
    mat3<T> m;
    m(0, 0) = one - two * (yy + zz);
    m(0, 1) = two * (xy + wz);
    m(0, 2) = two * (xz - wy);
    m(1, 0) = two * (xy - wz);
    m(1, 1) = one - two * (xx + zz);
    m(1, 2) = two * (yz + wx);
    m(2, 0) = two * (xz + wy);
    m(2, 1) = two * (yz - wx);
    m(2, 2) = one - two * (xx + yy);
    return m;
}

// The scalar form branches, so one square root and four divisions run; the form over a vector element selects, every
// arm evaluated element for element over the same operations in the same order, so the two agree to the bit. A unit
// radicand stands in where an arm is not taken and its own is zero or below - a taken arm's is one or more - so no
// arm roots a negative or divides by zero, and a NaN radicand flows through as the scalar form's does.
template<typename T>
TDM_INLINE typename std::enable_if<is_scalar_element<T>::value && is_floating_point_element<T>::value, quat<T>>::type
mat2quat(const mat3<T>& m) {
    const T zero = {};
    const T one{static_cast<T>(1)};
    const T two{static_cast<T>(2)};
    const T quarter{static_cast<T>(0.25)};
    const T traced = trace(m);
    if (traced > zero) {
        const T s = impl::sqrt(traced + one) * two;
        return quat<T>{(m(1, 2) - m(2, 1)) / s, (m(2, 0) - m(0, 2)) / s, (m(0, 1) - m(1, 0)) / s, quarter * s};
    }
    if ((m(0, 0) > m(1, 1)) && (m(0, 0) > m(2, 2))) {
        const T s = impl::sqrt(one + m(0, 0) - m(1, 1) - m(2, 2)) * two;
        return quat<T>{quarter * s, (m(0, 1) + m(1, 0)) / s, (m(0, 2) + m(2, 0)) / s, (m(1, 2) - m(2, 1)) / s};
    }
    if (m(1, 1) > m(2, 2)) {
        const T s = impl::sqrt(one + m(1, 1) - m(0, 0) - m(2, 2)) * two;
        return quat<T>{(m(0, 1) + m(1, 0)) / s, quarter * s, (m(1, 2) + m(2, 1)) / s, (m(2, 0) - m(0, 2)) / s};
    }
    const T s = impl::sqrt(one + m(2, 2) - m(0, 0) - m(1, 1)) * two;
    return quat<T>{(m(0, 2) + m(2, 0)) / s, (m(1, 2) + m(2, 1)) / s, quarter * s, (m(0, 1) - m(1, 0)) / s};
}

template<typename T>
TDM_INLINE typename std::enable_if<!is_scalar_element<T>::value && is_floating_point_element<T>::value, quat<T>>::type
mat2quat(const mat3<T>& m) {
    using E = typename element<T>::type;
    const T zero = {};
    const T one{static_cast<E>(1)};
    const T two{static_cast<E>(2)};
    const T quarter{static_cast<E>(0.25)};
    const T traced = trace(m);
    const T by_trace = traced + one;
    const T by_x = one + m(0, 0) - m(1, 1) - m(2, 2);
    const T by_y = one + m(1, 1) - m(0, 0) - m(2, 2);
    const T by_z = one + m(2, 2) - m(0, 0) - m(1, 1);
    const T s_trace = impl::sqrt(impl::select(by_trace <= zero, one, by_trace)) * two;
    const T s_x = impl::sqrt(impl::select(by_x <= zero, one, by_x)) * two;
    const T s_y = impl::sqrt(impl::select(by_y <= zero, one, by_y)) * two;
    const T s_z = impl::sqrt(impl::select(by_z <= zero, one, by_z)) * two;
    const quat<T> q_trace{(m(1, 2) - m(2, 1)) / s_trace,
                          (m(2, 0) - m(0, 2)) / s_trace,
                          (m(0, 1) - m(1, 0)) / s_trace,
                          quarter * s_trace};
    const quat<T> q_x{quarter * s_x, (m(0, 1) + m(1, 0)) / s_x, (m(0, 2) + m(2, 0)) / s_x, (m(1, 2) - m(2, 1)) / s_x};
    const quat<T> q_y{(m(0, 1) + m(1, 0)) / s_y, quarter * s_y, (m(1, 2) + m(2, 1)) / s_y, (m(2, 0) - m(0, 2)) / s_y};
    const quat<T> q_z{(m(0, 2) + m(2, 0)) / s_z, (m(1, 2) + m(2, 1)) / s_z, quarter * s_z, (m(0, 1) - m(1, 0)) / s_z};
    const quat<T> q_yz = tdm::select(m(1, 1) > m(2, 2), q_y, q_z);
    const quat<T> q_xyz = tdm::select(m(0, 0) > m(1, 1), tdm::select(m(0, 0) > m(2, 2), q_x, q_yz), q_yz);
    return tdm::select(traced > zero, q_trace, q_xyz);
}

// A vector rotated by a unit quaternion, q v q* in the two-cross form (t = 2 (xyz x v); v + w t + xyz x t): the
// rotation `v * quat2mat(rotation)` applies, within rounding of it (the doubled cross halves the headroom at the
// element's ceiling), the same under q and -q since every sign meets its twin in a product, and exact under the
// identity, at two cross products where the matrix costs its nine entries and a product.
template<typename T>
TDM_INLINE vec3<T> rotate(const vec3<T>& v, const quat<T>& rotation) {
    const vec3<T> axis{rotation.x, rotation.y, rotation.z};
    const vec3<T> t = cross(axis, v) * T{static_cast<typename element<T>::type>(2)};
    return v + t * rotation.w + cross(axis, t);
}

inline namespace projective {

// The axis-angle rotation in the column-vector form: for a positive direction a quarter turn about z takes x to -y
// (its pin, Rotate), the transpose of rotz over the same angle and direction and of the matrix of the quaternion of
// the same rotation.
template<typename T>
TDM_INLINE typename std::enable_if<is_floating_point_element<T>::value, mat4<T>>::type rotate(const vec3<T>& axis,
                                                                                              rad<T> angle,
                                                                                              rot_dir dir) {
    using E = typename element<T>::type;
    const T zero = {};
    const T one{static_cast<E>(1)};
    const rad<T> c{impl::cos(angle.value)};
    const rad<T> s{impl::sin(angle.value) * T{static_cast<E>(dir)}};
    const rad<T> one_minus_c = rad<T>{one} - c;
    const vec3<T> n = normalize(axis);
    mat4<T> m;
    m(0, 0) = n[0] * n[0] * one_minus_c.value + c.value;
    m(0, 1) = n[1] * n[0] * one_minus_c.value - n[2] * s.value;
    m(0, 2) = n[2] * n[0] * one_minus_c.value + n[1] * s.value;
    m(0, 3) = zero;
    m(1, 0) = n[0] * n[1] * one_minus_c.value + n[2] * s.value;
    m(1, 1) = n[1] * n[1] * one_minus_c.value + c.value;
    m(1, 2) = n[2] * n[1] * one_minus_c.value - n[0] * s.value;
    m(1, 3) = zero;
    m(2, 0) = n[0] * n[2] * one_minus_c.value - n[1] * s.value;
    m(2, 1) = n[1] * n[2] * one_minus_c.value + n[0] * s.value;
    m(2, 2) = n[2] * n[2] * one_minus_c.value + c.value;
    m(2, 3) = zero;
    m(3, 0) = zero;
    m(3, 1) = zero;
    m(3, 2) = zero;
    m(3, 3) = one;
    return m;
}

template<typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, mat4<T>>::type rotate(const mat4<T>& m,
                                                                                                    const vec3<T>& axis,
                                                                                                    rad<T> angle,
                                                                                                    rot_dir dir) {
    return m * rotate(axis, angle, dir);
}

template<typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, mat4<T>>::type
rotate(rad<T> x, rad<T> y, rad<T> z, rot_seq order, rot_sign signs) {
    return impl::homogeneous(euler2mat<T>(rad3<T>{x, y, z}, order, signs));
}

template<typename T>
TDM_FORCE_INLINE mat4<T> rotate(const quat<T>& rotation) {
    return impl::homogeneous(quat2mat(rotation));
}

template<typename T>
TDM_FORCE_INLINE mat4<T> rotate(const mat4<T>& m, const quat<T>& rotation) {
    return m * rotate(rotation);
}

template<typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, mat4<T>>::type
rotate(const mat4<T>& m, rad<T> x, rad<T> y, rad<T> z, rot_seq order, rot_sign signs) {
    return m * rotate(x, y, z, order, signs);
}

template<typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, mat4<T>>::type rotate(const rad3<T>& rotation,
                                                                                                    rot_seq order,
                                                                                                    rot_sign signs) {
    return rotate(rotation[0], rotation[1], rotation[2], order, signs);
}

template<typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, mat4<T>>::type rotate(const mat4<T>& m,
                                                                                                    const rad3<T>& rotation,
                                                                                                    rot_seq order,
                                                                                                    rot_sign signs) {
    return m * rotate(rotation[0], rotation[1], rotation[2], order, signs);
}

template<dim_t L, typename T>
TDM_FORCE_INLINE mat<L + 1, L + 1, T> scale(const vec<L, T>& factors) {
    vec<L + 1, T> diagonal{static_cast<T>(1)};
    for (dim_t i = {}; i < L; ++i) {
        diagonal[i] = factors[i];
    }
    return mat<L + 1, L + 1, T>::diagonal(diagonal);
}

template<dim_t L, typename T>
TDM_FORCE_INLINE mat<L + 1, L + 1, T> scale(const mat<L + 1, L + 1, T>& m, const vec<L, T>& factors) {
    return m * scale(factors);
}

template<dim_t L, typename T>
TDM_FORCE_INLINE mat<L + 1, L + 1, T> scale(T factor) {
    return scale(vec<L, T>{factor});
}

template<dim_t L, typename T>
TDM_FORCE_INLINE mat<L, L, T> scale(const mat<L, L, T>& m, T factor) {
    return scale(m, vec<L - 1, T>{factor});
}

template<dim_t L, typename T>
TDM_FORCE_INLINE mat<L + 1, L + 1, T> translate(const vec<L, T>& position) {
    auto m = mat<L + 1, L + 1, T>::identity();
    for (dim_t i = {}; i < L; ++i) {
        m(L, i) = position[i];
    }
    return m;
}

template<dim_t L, typename T>
TDM_FORCE_INLINE mat<L + 1, L + 1, T> translate(const mat<L + 1, L + 1, T>& m, const vec<L, T>& position) {
    return m * translate(position);
}

}  // namespace projective

namespace affine {

// The inverse of a transform's affine matrix: a rotation, mirrored or not, with one scale per row of the linear block
// over the leading rows and columns, and the translation in the last row. The last column is taken as the identity's,
// unread. Any scale per row the element's exponent allows inverts; what no scaling saves is an axis whose scale or its
// reciprocal leaves the element's range. Wherever the raw cofactor inverse stays in range - no product of it
// overflowing or underflowing, to infinity or into the subnormals - this is it, bit for bit, a power of two scaling
// exactly. The one exception is a term of the inverse translation the exponent span below a larger term of its sum:
// the sum's exponent brings it into or under the subnormals, where it rounds.
//
// Each row of the block is brought to unit magnitude by a power of two before the cofactors are formed, so the
// cofactors see the rotation (every entry at most one, the determinant of unit magnitude) whatever the scales; the raw
// scales leave the element's range at a scale past the cube root of it or at an anisotropy past it. A column of the
// inverse is taken back by the exponent of the block's row of the same index. The inverse translation is formed from
// each component of the translation and each entry of that inverse, both brought to unit magnitude by their own
// powers of two (a zero or non-finite one goes in as it stands), so a term is the product of two unit magnitudes at
// the sum of their exponents. A column's terms are summed at the largest exponent among its non-zero terms, and the
// sum is taken back by that exponent and the block row's together. So the sum is of unit magnitude whatever the
// translation, the terms that cancel meet at their own magnitude, and a large component's small term meets a small
// component's term of its own size where the components' exponents alone would round the second away.
//
// A block that is not such a transform - sheared or near singular, with a dynamic range beyond the element's exponent
// span within a row or across its cofactors - is outside the contract: an entry, the determinant or an inverse entry
// may still leave the range, to the zero matrix or to a non-finite result. A zero row and a singular block have no
// inverse and a non-finite block entry no exponent: each inverts to the zero matrix, as the singular case of
// `inverse` does. Singular is as `inverse` judges it, a computed cofactor determinant of exactly zero: a block whose
// rounding leaves the determinant of an exactly dependent set of rows non-zero inverts as `inverse` inverts it, a rank
// tolerance being the caller's policy. The translation is read as it stands, never judged, and a non-finite component
// propagates as it does through `inverse`. A floating-point scalar by construction: the exponent arithmetic is
// std::ilogb and std::ldexp, whose scaled values an integral element truncates as it does the cofactor inverse's, so
// it has no form here either. The namespace carries the variant: inside it the cofactor inverse is spelled
// tdm::inverse, which name hiding would otherwise read as this one.
template<dim_t N, typename T>
TDM_INLINE typename std::enable_if<is_scalar_element<T>::value && is_floating_point_element<T>::value, mat<N, N, T>>::type
inverse(const mat<N, N, T>& m) {
    static_assert(N >= 3, "affine::inverse: the linear block has at least two rows and columns");
    const T zero = {};
    mat<N - 1, N - 1, T> block = m.template submat<N - 1, N - 1>(0u, 0u);
    int row_exponents[N - 1] = {};
    for (dim_t row = {}; row < N - 1; ++row) {
        T largest = {};
        for (dim_t col = {}; col < N - 1; ++col) {
            const T magnitude = impl::abs(block(row, col));
            if (!(magnitude <= std::numeric_limits<T>::max())) {
                return mat<N, N, T>{};
            }
            largest = std::fmax(largest, magnitude);
        }
        if (!(largest > zero)) {
            return mat<N, N, T>{};
        }
        row_exponents[row] = std::ilogb(largest);
        for (dim_t col = {}; col < N - 1; ++col) {
            block(row, col) = std::ldexp(block(row, col), -row_exponents[row]);
        }
    }
    mat<N - 1, N - 1, T> inverted = tdm::inverse(block);
    if (inverted == mat<N - 1, N - 1, T>{}) {
        return mat<N, N, T>{};
    }
    vec<N - 1, T> translation;
    int translation_exponents[N - 1] = {};
    for (dim_t col = {}; col < N - 1; ++col) {
        translation[col] = m(N - 1, col);
        const T magnitude = impl::abs(translation[col]);
        if ((magnitude > zero) && (magnitude <= std::numeric_limits<T>::max())) {
            translation_exponents[col] = std::ilogb(magnitude);
            translation[col] = std::ldexp(translation[col], -translation_exponents[col]);
        }
    }
    vec<N - 1, T> inverted_translation;
    for (dim_t col = {}; col < N - 1; ++col) {
        T terms[N - 1] = {};
        int term_exponents[N - 1] = {};
        bool present = {};
        int sum_exponent = {};
        for (dim_t row = {}; row < N - 1; ++row) {
            T entry = inverted(row, col);
            const T magnitude = impl::abs(entry);
            term_exponents[row] = translation_exponents[row];
            if ((magnitude > zero) && (magnitude <= std::numeric_limits<T>::max())) {
                const int entry_exponent = std::ilogb(magnitude);
                entry = std::ldexp(entry, -entry_exponent);
                term_exponents[row] += entry_exponent;
            }
            terms[row] = translation[row] * entry;
            if (terms[row] != zero) {
                sum_exponent = present ? std::max(sum_exponent, term_exponents[row]) : term_exponents[row];
                present = true;
            }
        }
        T sum = {};
        for (dim_t row = {}; row < N - 1; ++row) {
            sum += std::ldexp(terms[row], term_exponents[row] - sum_exponent);
        }
        inverted_translation[col] = std::ldexp(-sum, sum_exponent - row_exponents[col]);
        for (dim_t row = {}; row < N - 1; ++row) {
            inverted(row, col) = std::ldexp(inverted(row, col), -row_exponents[col]);
        }
    }
    mat<N, N, T> out = impl::homogeneous(inverted);
    for (dim_t col = {}; col < N - 1; ++col) {
        out(N - 1, col) = inverted_translation[col];
    }
    return out;
}

}  // namespace affine

template<typename T>
TDM_FORCE_INLINE mat3<T> change_of_basis(const coord_sys& src, const coord_sys& dst) {
    // Row-vectors: v_dst = v_src * C
    // with C = B_src * B_dst^T  (since B_dst^{-1} = B_dst^T for orthonormal bases)
    return src.basis<T>() * transpose(dst.basis<T>());
}

// Convert a position or translation vector between coordinate systems.
// Both positions and translations are transformed by the change-of-basis matrix.
template<typename T>
TDM_FORCE_INLINE vec3<T> convert_position(const vec3<T>& pos, const mat3<T>& c) {
    return pos * c;
}

template<typename T>
TDM_FORCE_INLINE vec3<T> convert_position(const vec3<T>& pos, const coord_sys& src_cs, const coord_sys& dst_cs) {
    return convert_position(pos, change_of_basis<T>(src_cs, dst_cs));
}

// Convert a direction vector (normal, tangent) between coordinate systems.
// Optionally renormalizes the result (default: true).
template<typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, vec3<T>>::type
convert_direction(const vec3<T>& dir, const mat3<T>& c, bool renormalize = true) {
    const vec3<T> d = dir * c;
    return renormalize ? normalize(d) : d;
}

template<typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, vec3<T>>::type
convert_direction(const vec3<T>& dir, const coord_sys& src_cs, const coord_sys& dst_cs, bool renormalize = true) {
    return convert_direction(dir, change_of_basis<T>(src_cs, dst_cs), renormalize);
}

enum class sign_policy {
    // Treat scale as a directionless per-axis magnitude: discard any sign, so the result is always non-negative.
    // Correct for absolute scale factors (e.g. a neutral scale of ~1).
    discard,
    // Preserve each component's sign: a change of basis only permutes the axes, it must not flip signs.
    // Correct for signed scale deltas (offsets from a neutral scale, which may be negative).
    preserve
};

// Convert a scale vector between coordinate systems.
// A change of basis is a signed permutation. For a signed delta the similarity transform of the
// diagonal scaling cancels the axis-flip signs (they appear squared), leaving only the axis
// permutation, so sign_policy::preserve permutes by |c| and keeps each component's own sign.
// sign_policy::discard instead takes absolute values, treating scale as a directionless magnitude.
template<typename T>
TDM_FORCE_INLINE vec3<T> convert_scale(const vec3<T>& scale, const mat3<T>& c, sign_policy policy) {
    if (policy == sign_policy::preserve) {
        mat3<T> magnitude = c;
        for (dim_t ri = {}; ri < 3u; ++ri) {
            for (dim_t ci = {}; ci < 3u; ++ci) {
                magnitude[ri][ci] = impl::abs(magnitude[ri][ci]);
            }
        }
        return scale * magnitude;
    }
    const vec3<T> result = scale * c;
    return vec3<T>{impl::abs(result[0]), impl::abs(result[1]), impl::abs(result[2])};
}

template<typename T>
TDM_FORCE_INLINE vec3<T> convert_scale(const vec3<T>& scale,
                                       const coord_sys& src_cs,
                                       const coord_sys& dst_cs,
                                       sign_policy policy) {
    return convert_scale(scale, change_of_basis<T>(src_cs, dst_cs), policy);
}

template<typename T>
TDM_INLINE typename std::enable_if<is_floating_point_element<T>::value, rad3<T>>::type
convert_rotation(const rad3<T>& rotation,
                 const mat3<T>& c,
                 rot_seq src_seq,
                 const rot_sign& src_signs,
                 rot_seq dst_seq,
                 const rot_sign& dst_signs) {
    // Build source rotation matrix with src_signs applied per-axis.
    const mat3<T> r_src = euler2mat<T>(rotation, src_seq, src_signs);
    // Basis-change into destination coordinate system.
    const mat3<T> r_dst = transpose(c) * r_src * c;
    // Extract Euler angles with dst_signs applied per-axis.
    return mat2euler<T>(r_dst, dst_seq, dst_signs);
}

template<typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, rad3<T>>::type
convert_rotation(const rad3<T>& rotation,
                 const coord_sys& src_cs,
                 rot_seq src_seq,
                 const rot_sign& src_signs,
                 const coord_sys& dst_cs,
                 rot_seq dst_seq,
                 const rot_sign& dst_signs) {
    return convert_rotation(rotation, change_of_basis<T>(src_cs, dst_cs), src_seq, src_signs, dst_seq, dst_signs);
}

}  // namespace tdm
