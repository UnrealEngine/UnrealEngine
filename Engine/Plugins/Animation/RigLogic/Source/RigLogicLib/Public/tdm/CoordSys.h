// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "tdm/Types.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <limits>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace tdm {

namespace impl {

template<typename T>
TDM_FORCE_INLINE vec3<T> axis_vector(axis_dir axis) {
    using E = typename element<T>::type;
    const T zero = {};
    const T one{static_cast<E>(1.0)};
    const T minus_one{static_cast<E>(-1.0)};
    switch (axis) {
    case axis_dir::right:
        return {one, zero, zero};
    case axis_dir::left:
        return {minus_one, zero, zero};
    case axis_dir::up:
        return {zero, one, zero};
    case axis_dir::down:
        return {zero, minus_one, zero};
    case axis_dir::front:
        return {zero, zero, one};
    case axis_dir::back:
        return {zero, zero, minus_one};
    }
    return {zero, zero, zero};
}

}  // namespace impl

struct coord_sys {
    axis_dir x;
    axis_dir y;
    axis_dir z;

    template<typename T>
    TDM_FORCE_INLINE mat3<T> basis() const {
        // Rows of B are local axes expressed in canonical coordinates.
        // Row-vector: v_dst = v_src * C, with C = B_src * B_dst^T
        const vec3<T> vx = impl::axis_vector<T>(x);
        const vec3<T> vy = impl::axis_vector<T>(y);
        const vec3<T> vz = impl::axis_vector<T>(z);
        return mat3<T>{vx, vy, vz};
    }

    template<typename T>
    TDM_FORCE_INLINE chirality handedness() const {
        // The naming convention we use is that "front" is into screen, and "back" is from screen (towards the viewer). However,
        // the basis coordinate system, for a right handed system, would, for a X = right, Y = up, point Z towards the viewer,
        // i.e. it would make Z+ (0,0,1) point toward the viewer ("back") (the opposite of our convention). Because of legacy DNAs
        // that already have hard coded coordinate system description following the existing naming convention, we cannot simply
        // change the canonical basis to have front be "into screen", and "back" be towards the viewer. That is why we have a
        // clash with the naming and the mathematical basis representation and are forced to invert the logic for handedness, so
        // it would return a correct physical handedness for coordinate systems that follow our naming convention.
        const T det = determinant(basis<T>());
        return (det < static_cast<T>(0)) ? chirality::right : chirality::left;
    }

    // The basis is a signed permutation: its determinant is exactly +-1 over an integral element, where the three
    // products and two sums of 0 and +-1 are exact, and within eight epsilon over a floating-point one, the rounding
    // budget of those five operations with margin for an element whose arithmetic rounds them.
    template<typename T>
    TDM_FORCE_INLINE typename std::enable_if<std::is_integral<T>::value, bool>::type valid() const {
        const T det = determinant(basis<T>());
        return det == static_cast<T>(1) || det == static_cast<T>(-1);
    }

    template<typename T>
    TDM_FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, bool>::type valid() const {
        const T det = determinant(basis<T>());
        return std::fabs(std::fabs(det) - static_cast<T>(1)) < static_cast<T>(8) * std::numeric_limits<T>::epsilon();
    }
};

TDM_FORCE_INLINE bool operator==(const coord_sys& lhs, const coord_sys& rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z;
}

TDM_FORCE_INLINE bool operator!=(const coord_sys& lhs, const coord_sys& rhs) {
    return !(lhs == rhs);
}

TDM_FORCE_INLINE bool operator==(const rot_sign& lhs, const rot_sign& rhs) {
    return lhs.x == rhs.x && lhs.y == rhs.y && lhs.z == rhs.z;
}

TDM_FORCE_INLINE bool operator!=(const rot_sign& lhs, const rot_sign& rhs) {
    return !(lhs == rhs);
}

}  // namespace tdm
