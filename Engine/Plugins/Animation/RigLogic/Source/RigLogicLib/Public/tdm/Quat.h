// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "tdm/Ang.h"
#include "tdm/Arithmetic.h"
#include "tdm/Transforms.h"
#include "tdm/Types.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cmath>
#include <limits>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace tdm {

namespace impl {

// The two arms of quat::normalize, one per scale_policy: the reciprocal of the length multiplied through, where
// vec's divides by it.
template<scale_policy P, typename T>
TDM_FORCE_INLINE typename std::enable_if<P == scale_policy::normal, quat<T>>::type normalize(const quat<T>& q) {
    const T il = T{static_cast<typename element<T>::type>(1.0)} / q.length();
    return quat<T>{q.x * il, q.y * il, q.z * il, q.w * il};
}

template<scale_policy P, typename T>
TDM_FORCE_INLINE typename std::enable_if<P == scale_policy::any, quat<T>>::type normalize(const quat<T>& q) {
    using E = typename element<T>::type;
    const T one{static_cast<E>(1)};
    const T smallest{std::numeric_limits<E>::min()};
    const T epsilon{std::numeric_limits<E>::epsilon()};
    const T ax = impl::abs(q.x);
    const T ay = impl::abs(q.y);
    const T az = impl::abs(q.z);
    const T aw = impl::abs(q.w);
    T largest = {};
    largest = impl::select(ax > largest, ax, largest);
    largest = impl::select(ay > largest, ay, largest);
    largest = impl::select(az > largest, az, largest);
    largest = impl::select(aw > largest, aw, largest);
    const T lift = impl::select(largest < smallest, one / epsilon, impl::select(largest > one / smallest, epsilon, one));
    const T divisor = largest * lift;
    const quat<T> scaled{(q.x * lift) / divisor, (q.y * lift) / divisor, (q.z * lift) / divisor, (q.w * lift) / divisor};
    const T il = one / impl::sqrt(scaled.length2());
    const quat<T> rescued{scaled.x * il, scaled.y * il, scaled.z * il, scaled.w * il};
    const T l2 = q.length2();
    const auto above = l2 >= smallest;
    const auto below = l2 <= T{std::numeric_limits<E>::max()};
    const quat<T> unit = impl::normalize<scale_policy::normal>(q);
    return quat<T>{impl::select(above, impl::select(below, unit.x, rescued.x), rescued.x),
                   impl::select(above, impl::select(below, unit.y, rescued.y), rescued.y),
                   impl::select(above, impl::select(below, unit.z, rescued.z), rescued.z),
                   impl::select(above, impl::select(below, unit.w, rescued.w), rescued.w)};
}

template<typename T, rot_seq order>
struct euler_to_quat;

template<typename T>
struct euler_to_quat<T, rot_seq::xyz> {

    TDM_FORCE_INLINE quat<T> operator()(const rad3<T>& rot, rot_sign signs) {
        using E = typename element<T>::type;
        const T half{static_cast<E>(0.5)};
        const T hx = (rot[0].value * T{static_cast<E>(signs.x)}) * half;
        const T hy = (rot[1].value * T{static_cast<E>(signs.y)}) * half;
        const T hz = (rot[2].value * T{static_cast<E>(signs.z)}) * half;

        const T sx = impl::sin(hx);
        const T sy = impl::sin(hy);
        const T sz = impl::sin(hz);

        const T cx = impl::cos(hx);
        const T cy = impl::cos(hy);
        const T cz = impl::cos(hz);

        // Intrinsic XYZ: Rx * Ry * Rz
        const auto x = sx * cy * cz - cx * sy * sz;
        const auto y = cx * sy * cz + sx * cy * sz;
        const auto z = cx * cy * sz - sx * sy * cz;
        const auto w = cx * cy * cz + sx * sy * sz;

        return quat<T>{x, y, z, w};
    }
};

template<typename T>
struct euler_to_quat<T, rot_seq::xzy> {

    TDM_FORCE_INLINE quat<T> operator()(const rad3<T>& rot, rot_sign signs) {
        using E = typename element<T>::type;
        const T half{static_cast<E>(0.5)};
        const T hx = (rot[0].value * T{static_cast<E>(signs.x)}) * half;
        const T hy = (rot[1].value * T{static_cast<E>(signs.y)}) * half;
        const T hz = (rot[2].value * T{static_cast<E>(signs.z)}) * half;

        const T sx = impl::sin(hx);
        const T sy = impl::sin(hy);
        const T sz = impl::sin(hz);

        const T cx = impl::cos(hx);
        const T cy = impl::cos(hy);
        const T cz = impl::cos(hz);

        // Intrinsic XZY: Rx * Rz * Ry
        const auto x = sx * cy * cz + cx * sy * sz;
        const auto y = cx * sy * cz + sx * cy * sz;
        const auto z = cx * cy * sz - sx * sy * cz;
        const auto w = cx * cy * cz - sx * sy * sz;

        return quat<T>{x, y, z, w};
    }
};

template<typename T>
struct euler_to_quat<T, rot_seq::yxz> {

    TDM_FORCE_INLINE quat<T> operator()(const rad3<T>& rot, rot_sign signs) {
        using E = typename element<T>::type;
        const T half{static_cast<E>(0.5)};
        const T hx = (rot[0].value * T{static_cast<E>(signs.x)}) * half;
        const T hy = (rot[1].value * T{static_cast<E>(signs.y)}) * half;
        const T hz = (rot[2].value * T{static_cast<E>(signs.z)}) * half;

        const T sx = impl::sin(hx);
        const T sy = impl::sin(hy);
        const T sz = impl::sin(hz);

        const T cx = impl::cos(hx);
        const T cy = impl::cos(hy);
        const T cz = impl::cos(hz);

        // Intrinsic YXZ: Ry * Rx * Rz
        const auto x = sx * cy * cz - cx * sy * sz;
        const auto y = cx * sy * cz + sx * cy * sz;
        const auto z = cx * cy * sz + sx * sy * cz;
        const auto w = cx * cy * cz - sx * sy * sz;

        return quat<T>{x, y, z, w};
    }
};

template<typename T>
struct euler_to_quat<T, rot_seq::yzx> {

    TDM_FORCE_INLINE quat<T> operator()(const rad3<T>& rot, rot_sign signs) {
        using E = typename element<T>::type;
        const T half{static_cast<E>(0.5)};
        const T hx = (rot[0].value * T{static_cast<E>(signs.x)}) * half;
        const T hy = (rot[1].value * T{static_cast<E>(signs.y)}) * half;
        const T hz = (rot[2].value * T{static_cast<E>(signs.z)}) * half;

        const T sx = impl::sin(hx);
        const T sy = impl::sin(hy);
        const T sz = impl::sin(hz);

        const T cx = impl::cos(hx);
        const T cy = impl::cos(hy);
        const T cz = impl::cos(hz);

        // Intrinsic YZX: Ry * Rz * Rx
        const auto x = sx * cy * cz - cx * sy * sz;
        const auto y = cx * sy * cz - sx * cy * sz;
        const auto z = cx * cy * sz + sx * sy * cz;
        const auto w = cx * cy * cz + sx * sy * sz;

        return quat<T>{x, y, z, w};
    }
};

template<typename T>
struct euler_to_quat<T, rot_seq::zxy> {

    TDM_FORCE_INLINE quat<T> operator()(const rad3<T>& rot, rot_sign signs) {
        using E = typename element<T>::type;
        const T half{static_cast<E>(0.5)};
        const T hx = (rot[0].value * T{static_cast<E>(signs.x)}) * half;
        const T hy = (rot[1].value * T{static_cast<E>(signs.y)}) * half;
        const T hz = (rot[2].value * T{static_cast<E>(signs.z)}) * half;

        const T sx = impl::sin(hx);
        const T sy = impl::sin(hy);
        const T sz = impl::sin(hz);

        const T cx = impl::cos(hx);
        const T cy = impl::cos(hy);
        const T cz = impl::cos(hz);

        // Intrinsic ZXY: Rz * Rx * Ry
        const auto x = sx * cy * cz + cx * sy * sz;
        const auto y = cx * sy * cz - sx * cy * sz;
        const auto z = cx * cy * sz - sx * sy * cz;
        const auto w = cx * cy * cz + sx * sy * sz;

        return quat<T>{x, y, z, w};
    }
};

template<typename T>
struct euler_to_quat<T, rot_seq::zyx> {

    TDM_FORCE_INLINE quat<T> operator()(const rad3<T>& rot, rot_sign signs) {
        using E = typename element<T>::type;
        const T half{static_cast<E>(0.5)};
        const T hx = (rot[0].value * T{static_cast<E>(signs.x)}) * half;
        const T hy = (rot[1].value * T{static_cast<E>(signs.y)}) * half;
        const T hz = (rot[2].value * T{static_cast<E>(signs.z)}) * half;

        const T sx = impl::sin(hx);
        const T sy = impl::sin(hy);
        const T sz = impl::sin(hz);

        const T cx = impl::cos(hx);
        const T cy = impl::cos(hy);
        const T cz = impl::cos(hz);

        // Intrinsic ZYX: Rz * Ry * Rx
        const auto x = sx * cy * cz + cx * sy * sz;
        const auto y = cx * sy * cz - sx * cy * sz;
        const auto z = cx * cy * sz + sx * sy * cz;
        const auto w = cx * cy * cz - sx * sy * sz;

        return quat<T>{x, y, z, w};
    }
};

// The lock arm reads the coupled outer angles from the quaternion's own products of the entries the matrix extraction
// reads (mat_to_euler), onto the same angle with the other zero, so a quaternion and its matrix extract alike there.
template<typename T, rot_seq order>
struct quat_to_euler;

template<typename T>
struct quat_to_euler<T, rot_seq::xyz> {

    TDM_FORCE_INLINE rad3<T> operator()(const quat<T>& q, rot_sign signs) {
        using E = typename element<T>::type;
        const T zero = {};
        const T one{static_cast<E>(1.0)};
        const T half_pi = T{static_cast<E>(0.5)} * T{static_cast<E>(pi())};
        const T x2 = q.x + q.x;
        const T y2 = q.y + q.y;
        const T z2 = q.z + q.z;

        const T xx2 = q.x * x2;
        const T xy2 = q.x * y2;
        const T xz2 = q.x * z2;

        const T yy2 = q.y * y2;
        const T yz2 = q.y * z2;

        const T zz2 = q.z * z2;

        const T wx2 = q.w * x2;
        const T wy2 = q.w * y2;
        const T wz2 = q.w * z2;

        // Intrinsic XYZ: extract from Rx * Ry * Rz
        const T sy = xz2 - wy2;
        const auto in_range = impl::abs(sy) < impl::gimbal_lock_threshold<T>();
        const auto below = sy < zero;
        const T angle_x = impl::atan2(impl::select(in_range, yz2 + wx2, wx2 - yz2),
                                      impl::select(in_range, one - (xx2 + yy2), one - (xx2 + zz2)));
        const T angle_y =
            impl::select(in_range, impl::asin(impl::select(in_range, -sy, zero)), impl::select(below, half_pi, -half_pi));
        const T angle_z = impl::atan2(impl::select(in_range, xy2 + wz2, zero), impl::select(in_range, one - (yy2 + zz2), one));
        return rad3<T>{rad<T>{angle_x * T{static_cast<E>(signs.x)}},
                       rad<T>{angle_y * T{static_cast<E>(signs.y)}},
                       rad<T>{angle_z * T{static_cast<E>(signs.z)}}};
    }
};

template<typename T>
struct quat_to_euler<T, rot_seq::xzy> {

    TDM_FORCE_INLINE rad3<T> operator()(const quat<T>& q, rot_sign signs) {
        using E = typename element<T>::type;
        const T zero = {};
        const T one{static_cast<E>(1.0)};
        const T half_pi = T{static_cast<E>(0.5)} * T{static_cast<E>(pi())};
        const T x2 = q.x + q.x;
        const T y2 = q.y + q.y;
        const T z2 = q.z + q.z;

        const T xx2 = q.x * x2;
        const T xy2 = q.x * y2;
        const T xz2 = q.x * z2;

        const T yy2 = q.y * y2;
        const T yz2 = q.y * z2;

        const T zz2 = q.z * z2;

        const T wx2 = q.w * x2;
        const T wy2 = q.w * y2;
        const T wz2 = q.w * z2;

        // Intrinsic XZY: extract from Rx * Rz * Ry
        const T sz = xy2 + wz2;
        const auto in_range = impl::abs(sz) < impl::gimbal_lock_threshold<T>();
        const auto below = sz < zero;
        const T outer = impl::atan2(impl::select(in_range, wx2 - yz2, xz2 + wy2),
                                    impl::select(in_range, one - (xx2 + zz2), one - (xx2 + yy2)));
        const T angle_x = impl::select(in_range, outer, impl::select(below, -outer, outer));
        const T angle_y = impl::atan2(impl::select(in_range, wy2 - xz2, zero), impl::select(in_range, one - (yy2 + zz2), one));
        const T angle_z =
            impl::select(in_range, impl::asin(impl::select(in_range, sz, zero)), impl::select(below, -half_pi, half_pi));
        return rad3<T>{rad<T>{angle_x * T{static_cast<E>(signs.x)}},
                       rad<T>{angle_y * T{static_cast<E>(signs.y)}},
                       rad<T>{angle_z * T{static_cast<E>(signs.z)}}};
    }
};

template<typename T>
struct quat_to_euler<T, rot_seq::yxz> {

    TDM_FORCE_INLINE rad3<T> operator()(const quat<T>& q, rot_sign signs) {
        using E = typename element<T>::type;
        const T zero = {};
        const T one{static_cast<E>(1.0)};
        const T half_pi = T{static_cast<E>(0.5)} * T{static_cast<E>(pi())};
        const T x2 = q.x + q.x;
        const T y2 = q.y + q.y;
        const T z2 = q.z + q.z;

        const T xx2 = q.x * x2;
        const T xy2 = q.x * y2;
        const T xz2 = q.x * z2;

        const T yy2 = q.y * y2;
        const T yz2 = q.y * z2;

        const T zz2 = q.z * z2;

        const T wx2 = q.w * x2;
        const T wy2 = q.w * y2;
        const T wz2 = q.w * z2;

        // Intrinsic YXZ: extract from Ry * Rx * Rz
        const T sx = yz2 + wx2;
        const auto in_range = impl::abs(sx) < impl::gimbal_lock_threshold<T>();
        const auto below = sx < zero;
        const T outer = impl::atan2(impl::select(in_range, wy2 - xz2, xy2 + wz2),
                                    impl::select(in_range, one - (xx2 + yy2), one - (yy2 + zz2)));
        const T angle_x =
            impl::select(in_range, impl::asin(impl::select(in_range, sx, zero)), impl::select(below, -half_pi, half_pi));
        const T angle_y = impl::select(in_range, outer, impl::select(below, -outer, outer));
        const T angle_z = impl::atan2(impl::select(in_range, wz2 - xy2, zero), impl::select(in_range, one - (xx2 + zz2), one));
        return rad3<T>{rad<T>{angle_x * T{static_cast<E>(signs.x)}},
                       rad<T>{angle_y * T{static_cast<E>(signs.y)}},
                       rad<T>{angle_z * T{static_cast<E>(signs.z)}}};
    }
};

template<typename T>
struct quat_to_euler<T, rot_seq::yzx> {

    TDM_FORCE_INLINE rad3<T> operator()(const quat<T>& q, rot_sign signs) {
        using E = typename element<T>::type;
        const T zero = {};
        const T one{static_cast<E>(1.0)};
        const T half_pi = T{static_cast<E>(0.5)} * T{static_cast<E>(pi())};
        const T x2 = q.x + q.x;
        const T y2 = q.y + q.y;
        const T z2 = q.z + q.z;

        const T xx2 = q.x * x2;
        const T xy2 = q.x * y2;
        const T xz2 = q.x * z2;

        const T yy2 = q.y * y2;
        const T yz2 = q.y * z2;

        const T zz2 = q.z * z2;

        const T wx2 = q.w * x2;
        const T wy2 = q.w * y2;
        const T wz2 = q.w * z2;

        // Intrinsic YZX: extract from Ry * Rz * Rx
        const T sz = xy2 - wz2;
        const auto in_range = impl::abs(sz) < impl::gimbal_lock_threshold<T>();
        const auto below = sz < zero;
        const T angle_x = impl::atan2(impl::select(in_range, yz2 + wx2, zero), impl::select(in_range, one - (xx2 + zz2), one));
        const T angle_y = impl::atan2(impl::select(in_range, xz2 + wy2, wy2 - xz2),
                                      impl::select(in_range, one - (yy2 + zz2), one - (xx2 + yy2)));
        const T angle_z =
            impl::select(in_range, impl::asin(impl::select(in_range, -sz, zero)), impl::select(below, half_pi, -half_pi));
        return rad3<T>{rad<T>{angle_x * T{static_cast<E>(signs.x)}},
                       rad<T>{angle_y * T{static_cast<E>(signs.y)}},
                       rad<T>{angle_z * T{static_cast<E>(signs.z)}}};
    }
};

template<typename T>
struct quat_to_euler<T, rot_seq::zxy> {

    TDM_FORCE_INLINE rad3<T> operator()(const quat<T>& q, rot_sign signs) {
        using E = typename element<T>::type;
        const T zero = {};
        const T one{static_cast<E>(1.0)};
        const T half_pi = T{static_cast<E>(0.5)} * T{static_cast<E>(pi())};
        const T x2 = q.x + q.x;
        const T y2 = q.y + q.y;
        const T z2 = q.z + q.z;

        const T xx2 = q.x * x2;
        const T xy2 = q.x * y2;
        const T xz2 = q.x * z2;

        const T yy2 = q.y * y2;
        const T yz2 = q.y * z2;

        const T zz2 = q.z * z2;

        const T wx2 = q.w * x2;
        const T wy2 = q.w * y2;
        const T wz2 = q.w * z2;

        // Intrinsic ZXY: extract from Rz * Rx * Ry
        const T sx = yz2 - wx2;
        const auto in_range = impl::abs(sx) < impl::gimbal_lock_threshold<T>();
        const auto below = sx < zero;
        const T outer = impl::atan2(impl::select(in_range, xy2 + wz2, wy2 - xz2),
                                    impl::select(in_range, one - (xx2 + zz2), one - (yy2 + zz2)));
        const T angle_x =
            impl::select(in_range, impl::asin(impl::select(in_range, -sx, zero)), impl::select(below, half_pi, -half_pi));
        const T angle_y = impl::atan2(impl::select(in_range, xz2 + wy2, zero), impl::select(in_range, one - (xx2 + yy2), one));
        const T angle_z = impl::select(in_range, outer, impl::select(below, -outer, outer));
        return rad3<T>{rad<T>{angle_x * T{static_cast<E>(signs.x)}},
                       rad<T>{angle_y * T{static_cast<E>(signs.y)}},
                       rad<T>{angle_z * T{static_cast<E>(signs.z)}}};
    }
};

template<typename T>
struct quat_to_euler<T, rot_seq::zyx> {

    TDM_FORCE_INLINE rad3<T> operator()(const quat<T>& q, rot_sign signs) {
        using E = typename element<T>::type;
        const T zero = {};
        const T one{static_cast<E>(1.0)};
        const T half_pi = T{static_cast<E>(0.5)} * T{static_cast<E>(pi())};
        const T x2 = q.x + q.x;
        const T y2 = q.y + q.y;
        const T z2 = q.z + q.z;

        const T xx2 = q.x * x2;
        const T xy2 = q.x * y2;
        const T xz2 = q.x * z2;

        const T yy2 = q.y * y2;
        const T yz2 = q.y * z2;

        const T zz2 = q.z * z2;

        const T wx2 = q.w * x2;
        const T wy2 = q.w * y2;
        const T wz2 = q.w * z2;

        // Intrinsic ZYX: extract from Rz * Ry * Rx
        const T sy = xz2 + wy2;
        const auto in_range = impl::abs(sy) < impl::gimbal_lock_threshold<T>();
        const auto below = sy < zero;
        const T outer = impl::atan2(impl::select(in_range, wx2 - yz2, xy2 + wz2),
                                    impl::select(in_range, one - (xx2 + yy2), one - (xx2 + zz2)));
        const T angle_x = impl::select(in_range, outer, impl::select(below, -outer, outer));
        const T angle_y =
            impl::select(in_range, impl::asin(impl::select(in_range, sy, zero)), impl::select(below, -half_pi, half_pi));
        const T angle_z = impl::atan2(impl::select(in_range, wz2 - xy2, zero), impl::select(in_range, one - (yy2 + zz2), one));
        return rad3<T>{rad<T>{angle_x * T{static_cast<E>(signs.x)}},
                       rad<T>{angle_y * T{static_cast<E>(signs.y)}},
                       rad<T>{angle_z * T{static_cast<E>(signs.z)}}};
    }
};

// A runtime-order dispatcher reaches a vector element's conversion as one function per order (six bodies inlined into
// one function take MSVC's optimizer minutes, and its heap under the address sanitizer) and a scalar's inline, so
// that the caller's floating-point model stays the body's: an out-of-line body is one linker-chosen copy across
// translation units.
template<rot_seq order, typename T>
TDM_FORCE_INLINE typename std::enable_if<is_scalar_element<T>::value && is_floating_point_element<T>::value, quat<T>>::type
euler2quat(const rad3<T>& rot, rot_sign signs) {
    return euler_to_quat<T, order>()(rot, signs);
}

template<rot_seq order, typename T>
TDM_NOINLINE typename std::enable_if<!is_scalar_element<T>::value && is_floating_point_element<T>::value, quat<T>>::type
euler2quat(const rad3<T>& rot, rot_sign signs) {
    return euler_to_quat<T, order>()(rot, signs);
}

template<typename T>
TDM_NOINLINE typename std::enable_if<is_floating_point_element<T>::value, quat<T>>::type euler2quat(const rad3<T>& rot,
                                                                                                    rot_seq order,
                                                                                                    rot_sign signs) {
    switch (order) {
    case rot_seq::xyz:
        return euler2quat<rot_seq::xyz>(rot, signs);
    case rot_seq::xzy:
        return euler2quat<rot_seq::xzy>(rot, signs);
    case rot_seq::yxz:
        return euler2quat<rot_seq::yxz>(rot, signs);
    case rot_seq::yzx:
        return euler2quat<rot_seq::yzx>(rot, signs);
    case rot_seq::zxy:
        return euler2quat<rot_seq::zxy>(rot, signs);
    case rot_seq::zyx:
        return euler2quat<rot_seq::zyx>(rot, signs);
    }
    return {};
}

template<rot_seq order, typename T>
TDM_FORCE_INLINE typename std::enable_if<is_scalar_element<T>::value && is_floating_point_element<T>::value, rad3<T>>::type
quat2euler(const quat<T>& q, rot_sign signs) {
    return quat_to_euler<T, order>()(q, signs);
}

template<rot_seq order, typename T>
TDM_NOINLINE typename std::enable_if<!is_scalar_element<T>::value && is_floating_point_element<T>::value, rad3<T>>::type
quat2euler(const quat<T>& q, rot_sign signs) {
    return quat_to_euler<T, order>()(q, signs);
}

template<typename T>
TDM_NOINLINE typename std::enable_if<is_floating_point_element<T>::value, rad3<T>>::type quat2euler(const quat<T>& q,
                                                                                                    rot_seq order,
                                                                                                    rot_sign signs) {
    switch (order) {
    case rot_seq::xyz:
        return quat2euler<rot_seq::xyz>(q, signs);
    case rot_seq::xzy:
        return quat2euler<rot_seq::xzy>(q, signs);
    case rot_seq::yxz:
        return quat2euler<rot_seq::yxz>(q, signs);
    case rot_seq::yzx:
        return quat2euler<rot_seq::yzx>(q, signs);
    case rot_seq::zxy:
        return quat2euler<rot_seq::zxy>(q, signs);
    case rot_seq::zyx:
        return quat2euler<rot_seq::zyx>(q, signs);
    }
    return {};
}

}  // namespace impl

template<typename T>
struct quat {
    using value_type = T;

    value_type x;
    value_type y;
    value_type z;
    value_type w;

    TDM_FORCE_INLINE quat() :
        x{},
        y{},
        z{},
        w{static_cast<typename element<value_type>::type>(1.0)} {
    }

    TDM_FORCE_INLINE quat(value_type x_, value_type y_, value_type z_, value_type w_) :
        x{x_},
        y{y_},
        z{z_},
        w{w_} {
    }

    template<rot_seq order, typename..., typename V = T>
    TDM_FORCE_INLINE static typename std::enable_if<is_floating_point_element<V>::value, quat<T>>::type
    from_euler(const rad3<T>& rot, rot_sign signs) {
        return impl::euler_to_quat<value_type, order>()(rot, signs);
    }

    template<typename V = T, typename TEnable = typename std::enable_if<is_floating_point_element<V>::value>::type>
    TDM_FORCE_INLINE explicit quat(const rad3<value_type>& rot, rot_seq order, rot_sign signs) :
        quat{impl::euler2quat(rot, order, signs)} {
    }

    TDM_FORCE_INLINE quat& operator+=(const quat& rhs) {
        x += rhs.x;
        y += rhs.y;
        z += rhs.z;
        w += rhs.w;
        return *this;
    }

    TDM_FORCE_INLINE quat& operator-=(const quat& rhs) {
        x -= rhs.x;
        y -= rhs.y;
        z -= rhs.z;
        w -= rhs.w;
        return *this;
    }

    TDM_FORCE_INLINE quat& operator*=(const quat& rhs) {
        const quat lhs{*this};
        x = lhs.w * rhs.x + lhs.x * rhs.w + lhs.y * rhs.z - lhs.z * rhs.y;
        y = lhs.w * rhs.y + lhs.y * rhs.w + lhs.z * rhs.x - lhs.x * rhs.z;
        z = lhs.w * rhs.z + lhs.z * rhs.w + lhs.x * rhs.y - lhs.y * rhs.x;
        w = lhs.w * rhs.w - lhs.x * rhs.x - lhs.y * rhs.y - lhs.z * rhs.z;
        return *this;
    }

    TDM_FORCE_INLINE quat& operator*=(value_type val) {
        x *= val;
        y *= val;
        z *= val;
        w *= val;
        return *this;
    }

    TDM_FORCE_INLINE quat& operator/=(value_type val) {
        x /= val;
        y /= val;
        z /= val;
        w /= val;
        return *this;
    }

    TDM_FORCE_INLINE quat operator-() const {
        return quat{-x, -y, -z, -w};
    }

    template<rot_seq order, typename..., typename V = T>
    TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<V>::value, rad3<value_type>>::type
    euler(rot_sign signs) const {
        return impl::quat_to_euler<value_type, order>()(*this, signs);
    }

    template<typename..., typename V = T>
    TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<V>::value, rad3<value_type>>::type
    euler(rot_seq order, rot_sign signs) const {
        return impl::quat2euler(*this, order, signs);
    }

    TDM_FORCE_INLINE quat& negate() {
        x = -x;
        y = -y;
        z = -z;
        w = -w;
        return *this;
    }

    TDM_FORCE_INLINE value_type length2() const {
        return x * x + y * y + z * z + w * w;
    }

    template<typename..., typename V = T>
    TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<V>::value, V>::type length() const {
        return impl::sqrt(length2());
    }

    template<scale_policy P = scale_policy::normal, typename..., typename V = T>
    TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<V>::value, quat&>::type normalize() {
        return *this = impl::normalize<P>(*this);
    }
};

template<typename T>
TDM_FORCE_INLINE bool operator==(const quat<T>& lhs, const quat<T>& rhs) {
    return (lhs.x == rhs.x) && (lhs.y == rhs.y) && (lhs.z == rhs.z) && (lhs.w == rhs.w);
}

template<typename T>
TDM_FORCE_INLINE bool operator!=(const quat<T>& lhs, const quat<T>& rhs) {
    return !(lhs == rhs);
}

template<typename T>
TDM_FORCE_INLINE quat<T> operator+(const quat<T>& lhs, const quat<T>& rhs) {
    return impl::sum<quat<T>>(lhs, rhs);
}

template<typename T>
TDM_FORCE_INLINE quat<T> operator-(const quat<T>& lhs, const quat<T>& rhs) {
    return impl::difference<quat<T>>(lhs, rhs);
}

template<typename T>
TDM_FORCE_INLINE quat<T> operator*(const quat<T>& lhs, const quat<T>& rhs) {
    return impl::product<quat<T>>(lhs, rhs);
}

template<typename T>
TDM_FORCE_INLINE quat<T> operator*(const quat<T>& lhs, T rhs) {
    return impl::product<quat<T>>(lhs, rhs);
}

template<typename T>
TDM_FORCE_INLINE quat<T> operator*(T lhs, const quat<T>& rhs) {
    return impl::product<quat<T>>(rhs, lhs);
}

template<typename T>
TDM_FORCE_INLINE quat<T> operator/(const quat<T>& lhs, T rhs) {
    return impl::quotient<quat<T>>(lhs, rhs);
}

}  // namespace tdm
