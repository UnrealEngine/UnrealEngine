// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <type_traits>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

// A consumer that pins a floating-point model on a kernel region (MSVC float_control / fp_contract, GCC optimize
// pragmas) gets no inlining across that region's boundary unless forced; every trivial member of the value types
// (constructors, assignment, element access, arithmetic and comparison operators, the length path) carries
// this so such kernels never call one out of line.
#if defined(_MSC_VER)
    #define TDM_FORCE_INLINE __forceinline
#elif defined(__GNUC__)
    #define TDM_FORCE_INLINE inline __attribute__((always_inline))
#else
    #define TDM_FORCE_INLINE inline
#endif

// A runtime-order dispatcher's per-rot_seq specialization for a vector element stays a function of its own (Quat.h,
// Transforms.h): six inlined bodies over a synthesized width take MSVC's optimizer minutes.
#if defined(_MSC_VER)
    #define TDM_NOINLINE __declspec(noinline)
#elif defined(__GNUC__)
    #define TDM_NOINLINE __attribute__((noinline))
#else
    #define TDM_NOINLINE
#endif

// A translation unit that flattens TDM's heavier bodies into its own code (a kernel) defines TDM_INLINE_POLICY as
// TDM_INLINE_POLICY_AGGRESSIVE before its first TDM include; the choice is codegen only, every value bit-identical, so
// it is made per translation unit.
// The rule is on the body, free function or member alike. A tiny one (a forwarder, a per-component operator) is
// TDM_FORCE_INLINE under either policy, and TDM_INLINE marks a heavier one (a trigonometric conversion, a spherical
// interpolation, a product or inverse of matrices).
// A body split out of one form - a per-rot_seq specialization's operator(), a per-policy arm - is TDM_FORCE_INLINE
// whatever its weight: it is part of the form that names the order or the policy, and that form's own marking
// decides, so a caller under the normal policy never reaches the body through a second call.
// A runtime-order dispatcher onto TDM_NOINLINE forms is TDM_NOINLINE itself, one call per site instead of its switch
// at every one.
#define TDM_INLINE_POLICY_NORMAL 1
#define TDM_INLINE_POLICY_AGGRESSIVE 2
#if !defined(TDM_INLINE_POLICY)
    #define TDM_INLINE_POLICY TDM_INLINE_POLICY_NORMAL
#endif
#if TDM_INLINE_POLICY == TDM_INLINE_POLICY_NORMAL
    #define TDM_INLINE inline
#elif TDM_INLINE_POLICY == TDM_INLINE_POLICY_AGGRESSIVE
    #define TDM_INLINE TDM_FORCE_INLINE
#else
    #error "TDM_INLINE_POLICY must be TDM_INLINE_POLICY_NORMAL or TDM_INLINE_POLICY_AGGRESSIVE"
#endif

namespace tdm {

// Scalar types

using dim_t = std::size_t;

namespace impl {

template<typename T>
struct dependent_false : std::false_type {};

}  // namespace impl

// The one place TDM reads an element type T: an arithmetic type through the specialization below, a vector of them
// through the one its integrator supplies, each with every member here: `type` (the arithmetic type, so a template
// spells a literal as `T{static_cast<typename element<T>::type>(0.5)}` and broadcasts it), `mask` (what a comparison
// of two T yields), `wide`, `value` (the one value of a T that is not wide), `select` and the math functions. A
// function whose result is a quotient by a matrix or an inverse, a root or an angle takes an element whose `type` is
// floating-point alone (`is_floating_point_element`), an integral one truncating it; every other - sums, products,
// permutations, a determinant, and the division by a scalar or a vector, which is the element's own - takes either.
// Besides its specialization an element type satisfies what TDM writes directly: `T{}` is zero, `T{type}` broadcasts,
// binary and compound + - * /, unary -, and < <= > >= == yielding `mask`. The enabling parameter is named: SWIG 4.0.2,
// which wraps TDM's consumers, rejects an unnamed template parameter.
template<typename T, typename TEnable = void>
struct element {
    static_assert(impl::dependent_false<T>::value,
                  "tdm::element<T>: T is neither an arithmetic type nor a type with an element specialization");
};

template<typename T>
struct element<T, typename std::enable_if<std::is_arithmetic<T>::value>::type> {
    using type = T;
    using mask = bool;
    // More than one value: a comparison yields a per-value mask, so the selecting form applies.
    static constexpr bool wide = false;

    static TDM_FORCE_INLINE type value(const T& v) {
        return v;
    }

    static TDM_FORCE_INLINE T select(mask m, const T& a, const T& b) {
        return m ? a : b;
    }

    static TDM_FORCE_INLINE T abs(const T& v) {
        return std::abs(v);
    }

    static TDM_FORCE_INLINE T sqrt(const T& v) {
        return std::sqrt(v);
    }

    static TDM_FORCE_INLINE T copysign(const T& magnitude, const T& sign) {
        return std::copysign(magnitude, sign);
    }

    static TDM_FORCE_INLINE T sin(const T& v) {
        return std::sin(v);
    }

    static TDM_FORCE_INLINE T cos(const T& v) {
        return std::cos(v);
    }

    static TDM_FORCE_INLINE T asin(const T& v) {
        return std::asin(v);
    }

    static TDM_FORCE_INLINE T acos(const T& v) {
        return std::acos(v);
    }

    static TDM_FORCE_INLINE T atan2(const T& y, const T& x) {
        return std::atan2(y, x);
    }
};

// The element's functions as TDM's formulas call them, qualified: ordinary lookup alone, so an integrator's element type
// can keep functions of these names in its own namespace without argument-dependent lookup reaching them. The arcsine
// and the atan2 are Computations.h's, under their fast-polynomial knobs.
namespace impl {

template<typename T>
TDM_FORCE_INLINE typename element<T>::type value(const T& v) {
    return element<T>::value(v);
}

template<typename T>
TDM_FORCE_INLINE T select(const typename element<T>::mask& m, const T& a, const T& b) {
    return element<T>::select(m, a, b);
}

template<typename T>
TDM_FORCE_INLINE T abs(const T& v) {
    return element<T>::abs(v);
}

template<typename T>
TDM_FORCE_INLINE T sqrt(const T& v) {
    return element<T>::sqrt(v);
}

template<typename T>
TDM_FORCE_INLINE T copysign(const T& magnitude, const T& sign) {
    return element<T>::copysign(magnitude, sign);
}

template<typename T>
TDM_FORCE_INLINE T sin(const T& v) {
    return element<T>::sin(v);
}

template<typename T>
TDM_FORCE_INLINE T cos(const T& v) {
    return element<T>::cos(v);
}

template<typename T>
TDM_FORCE_INLINE T acos(const T& v) {
    return element<T>::acos(v);
}

}  // namespace impl

// Whether `T` is its own element: a scalar, as against a vector of them.
template<typename T>
struct is_scalar_element : std::is_same<typename element<T>::type, T> {};

// Whether the element `type` of `T` is floating-point. A function over a scalar alone pairs it with is_scalar_element;
// one whose T is any type the caller passes (degrees, radians, coord_sys::valid) tests T itself, where reading
// tdm::element would be the static_assert's hard error and no substitution failure.
template<typename T>
struct is_floating_point_element : std::is_floating_point<typename element<T>::type> {};

// Vector types

template<dim_t L, typename T>
struct vec;

template<typename T>
using vec2 = vec<2, T>;

template<typename T>
using vec3 = vec<3, T>;

template<typename T>
using vec4 = vec<4, T>;

// Common vector types

template<dim_t L>
using ivec = vec<L, int>;

using ivec2 = ivec<2>;
using ivec3 = ivec<3>;
using ivec4 = ivec<4>;

template<dim_t L>
using fvec = vec<L, float>;

using fvec2 = fvec<2>;
using fvec3 = fvec<3>;
using fvec4 = fvec<4>;

// Matrix types

template<dim_t R, dim_t C, typename T>
struct mat;

template<typename T>
using mat2 = mat<2, 2, T>;

template<typename T>
using mat3 = mat<3, 3, T>;

template<typename T>
using mat4 = mat<4, 4, T>;

// Common matrix types

template<dim_t R, dim_t C>
using imat = mat<R, C, int>;

using imat2 = imat<2, 2>;
using imat3 = imat<3, 3>;
using imat4 = imat<4, 4>;

template<dim_t R, dim_t C>
using fmat = mat<R, C, float>;

using fmat2 = fmat<2, 2>;
using fmat3 = fmat<3, 3>;
using fmat4 = fmat<4, 4>;

// Angle types
template<typename T, typename TUnit>
struct ang;

namespace impl {

struct radians;
struct degrees;

}  // namespace impl

template<typename T>
using deg = ang<T, impl::degrees>;

template<typename T>
using rad = ang<T, impl::radians>;

template<typename T>
using deg3 = vec3<deg<T>>;

template<typename T>
using rad3 = vec3<rad<T>>;

using fdeg = deg<float>;
using fdeg3 = deg3<float>;
using frad = rad<float>;
using frad3 = rad3<float>;

// Quaternion types

template<typename T>
struct quat;

using fquat = quat<float>;

enum class chirality {
    left = -1,
    right = 1
};

// How normalize reads the scale of its input.
// A pair of overloads selected by `P == <enumerator>` in the return type gives each policy enum a template-parameter
// position of its own - normalize's pairs the first, slerp's the second: MSVC v140 identifies that expression by the
// parameter's position and the enumerator's value alone, whatever the enum, and instantiates one pair's for another.
enum class scale_policy {
    // normalize()'s own bits, defined where the squared length is a normal number; elsewhere the arithmetic's.
    normal,
    // Any finite scale: the same bits as `normal` wherever that is defined; elsewhere the input divided by its
    // largest component magnitude is normalized instead, the unit of the input's direction; a zero or non-finite
    // input is NaN throughout. Both arms are evaluated and selected, on the squared length's comparisons with the
    // smallest normal and the largest finite value, under round to nearest with subnormals kept and infinities
    // compared as the arithmetic yields them: a flushed square, a sum saturated by a directed rounding or a model
    // that assumes finite math moves a record across the thresholds, where `any` then reads as `normal` does.
    any
};

enum class rot_seq {
    xyz,
    xzy,
    yxz,
    yzx,
    zxy,
    zyx
};

// The sign of a value; `none` is no sign: as a rot_dir an unauthored direction, which the rotation conversions do not
// expect (rotx(x, none) multiplies the sine by 0).
enum class sign {
    negative = -1,
    none = 0,
    positive = 1
};

constexpr sign operator*(sign lhs, sign rhs) {
    return static_cast<sign>(static_cast<int>(lhs) * static_cast<int>(rhs));
}

using rot_dir = sign;

struct rot_sign {
    rot_dir x;
    rot_dir y;
    rot_dir z;
};

enum class axis_dir {
    left,
    right,
    up,
    down,
    front,
    back
};

struct coord_sys;

}  // namespace tdm
