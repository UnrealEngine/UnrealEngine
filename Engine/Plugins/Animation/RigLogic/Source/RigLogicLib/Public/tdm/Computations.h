// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "tdm/Ang.h"
#include "tdm/Mat.h"
#include "tdm/Types.h"
#include "tdm/Vec.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cmath>
#include <limits>
#include <utility>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace tdm {

// The 7-degree minimax polynomial of acos(|x|) as asin: the root's argument is clamped, so |x| a little above 1 lands
// on +-pi/2, far outside the domain the polynomial overflows to NaN. Generic over the element, every element the
// scalar's bits.
template<typename T>
TDM_INLINE typename std::enable_if<is_floating_point_element<T>::value, T>::type fastasin(const T& value) {
    using E = typename element<T>::type;
    const T zero = {};
    const T half_pi{static_cast<E>(1.5707963050)};
    const auto nonnegative = value >= zero;
    const T v = impl::abs(value);
    T omx = T{static_cast<E>(1.0)} - v;
    omx = impl::select(omx < zero, zero, omx);
    const T root = impl::sqrt(omx);
    T r{-static_cast<E>(0.0012624911)};
    r = r * v + T{static_cast<E>(0.0066700901)};
    r = r * v - T{static_cast<E>(0.0170881256)};
    r = r * v + T{static_cast<E>(0.0308918810)};
    r = r * v - T{static_cast<E>(0.0501743046)};
    r = r * v + T{static_cast<E>(0.0889789874)};
    r = r * v - T{static_cast<E>(0.2145988016)};
    r = r * v + half_pi;
    r = r * root;
    return impl::select(nonnegative, half_pi - r, r - half_pi);
}

// atan2 of finite arguments within 4e-7 radians of the exact value (measured 2.7e-7, 1.8 units in the last place):
// the ratio of the smaller magnitude to the larger through a degree-19 odd minimax polynomial for atan on [0, 1],
// folded back by octant; the signs of zero follow libm (atan2(+-0, x < 0) is +-pi, atan2(+-0, x >= 0) is +-0) and a
// NaN propagates. Infinite arguments are outside the contract (two give NaN where libm gives odd multiples of pi/4).
template<typename T>
TDM_INLINE typename std::enable_if<is_floating_point_element<T>::value, T>::type fastatan2(const T& y, const T& x) {
    using E = typename element<T>::type;
    const T zero = {};
    const T one{static_cast<E>(1.0)};
    const T ax = impl::abs(x);
    const T ay = impl::abs(y);
    const auto swap = ay > ax;
    const T numerator = impl::select(swap, ax, ay);
    const T denominator = impl::select(swap, ay, ax);
    const T a = numerator / impl::select(denominator == zero, one, denominator);
    const T z = a * a;
    T p{static_cast<E>(-1.6023980615e-03)};
    p = p * z + T{static_cast<E>(1.0025476634e-02)};
    p = p * z + T{static_cast<E>(-2.9446217322e-02)};
    p = p * z + T{static_cast<E>(5.6127042253e-02)};
    p = p * z + T{static_cast<E>(-8.2897414251e-02)};
    p = p * z + T{static_cast<E>(1.0910271998e-01)};
    p = p * z + T{static_cast<E>(-1.4255461732e-01)};
    p = p * z + T{static_cast<E>(1.9997619899e-01)};
    p = p * z + T{static_cast<E>(-3.3333262863e-01)};
    T t = (a * z) * p + a;
    t = impl::select(swap, T{static_cast<E>(1.5707963267948966)} - t, t);
    const auto negative_x = impl::copysign(one, x) < zero;
    t = impl::select(negative_x, T{static_cast<E>(3.141592653589793)} - t, t);
    return impl::copysign(t, y);
}

namespace impl {

// The arcsine and the atan2 the rotation conversions, the twist angle and the given-arc slerp take: without the knob
// the element's (the libm's for a scalar), with TDM_ENABLE_FAST_ASIN `asin` is `fastasin`, with TDM_ENABLE_FAST_ATAN2
// `atan2` is `fastatan2`. A knob must agree across every translation unit of a build: the bodies are inline and one
// linker-chosen copy serves them all.
#if defined(TDM_ENABLE_FAST_ASIN)
template<typename T>
TDM_FORCE_INLINE T asin(const T& value) {
    return fastasin(value);
}

#else
template<typename T>
TDM_FORCE_INLINE T asin(const T& value) {
    return element<T>::asin(value);
}

#endif

#if defined(TDM_ENABLE_FAST_ATAN2)
template<typename T>
TDM_FORCE_INLINE T atan2(const T& y, const T& x) {
    return fastatan2(y, x);
}

#else
template<typename T>
TDM_FORCE_INLINE T atan2(const T& y, const T& x) {
    return element<T>::atan2(y, x);
}

#endif

}  // namespace impl

template<typename T>
TDM_FORCE_INLINE vec3<T> cross(const vec3<T>& lhs, const vec3<T>& rhs) {
    return vec3<T>{lhs[1] * rhs[2] - lhs[2] * rhs[1], lhs[2] * rhs[0] - lhs[0] * rhs[2], lhs[0] * rhs[1] - lhs[1] * rhs[0]};
}

template<dim_t L, typename T>
TDM_FORCE_INLINE T dot(const vec<L, T>& lhs, const vec<L, T>& rhs) {
    return (lhs * rhs).sum();
}

template<typename T>
TDM_FORCE_INLINE T dot(const quat<T>& q1, const quat<T>& q2) {
    return q1.x * q2.x + q1.y * q2.y + q1.z * q2.z + q1.w * q2.w;
}

template<dim_t L, typename T>
TDM_FORCE_INLINE vec<L, T> negate(vec<L, T> v) {
    return v.negate();
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<R, C, T> negate(mat<R, C, T> m) {
    return m.negate();
}

template<typename T>
TDM_FORCE_INLINE quat<T> negate(quat<T> q) {
    return q.negate();
}

template<dim_t L, typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, T>::type length(const vec<L, T>& v) {
    return v.length();
}

template<typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, T>::type length(const quat<T>& q) {
    return q.length();
}

template<scale_policy P = scale_policy::normal, dim_t L, typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, vec<L, T>>::type normalize(vec<L, T> v) {
    return v.template normalize<P>();
}

template<scale_policy P = scale_policy::normal, typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, quat<T>>::type normalize(quat<T> q) {
    return q.template normalize<P>();
}

// The unit of q, and `fallback` where q's squared length is zero - the zero quaternion, or one whose squares all
// underflow - selected, not branched: one squared length serves the test and the root, which takes one where the
// fallback is selected, so nothing divides by zero, and everywhere else the bits are normalize's. Under the normal
// policy alone, `any` answering a zero input itself, and over a quaternion alone: a rotation has the identity to
// fall back to, a vector no direction to name.
template<scale_policy P = scale_policy::normal, typename T>
TDM_FORCE_INLINE typename std::enable_if<(P == scale_policy::normal) && is_floating_point_element<T>::value, quat<T>>::type
normalize(const quat<T>& q, const quat<T>& fallback) {
    const T zero = {};
    const T one{static_cast<typename element<T>::type>(1.0)};
    const T l2 = q.length2();
    const auto vanished = l2 == zero;
    const T il = one / impl::sqrt(impl::select(vanished, one, l2));
    return quat<T>{impl::select(vanished, fallback.x, q.x * il),
                   impl::select(vanished, fallback.y, q.y * il),
                   impl::select(vanished, fallback.z, q.z * il),
                   impl::select(vanished, fallback.w, q.w * il)};
}

// A quaternion or a vector blended by one mask, component for component. Beside the element's select in namespace
// tdm, not impl: an overload of impl::select would have the element's deduce T as the quaternion and instantiate
// element<quat<T>>, whose static_assert is a hard error, not a substitution failure.
template<typename T>
TDM_FORCE_INLINE quat<T> select(const typename element<T>::mask& m, const quat<T>& a, const quat<T>& b) {
    return quat<T>{impl::select(m, a.x, b.x), impl::select(m, a.y, b.y), impl::select(m, a.z, b.z), impl::select(m, a.w, b.w)};
}

template<dim_t L, typename T>
TDM_FORCE_INLINE vec<L, T> select(const typename element<T>::mask& m, const vec<L, T>& a, const vec<L, T>& b) {
    vec<L, T> selected{a};
    for (dim_t i = {}; i < L; ++i) {
        selected[i] = impl::select(m, selected[i], b[i]);
    }
    return selected;
}

// `value` held to [low, high] by the two comparisons of std::min(std::max(value, low), high), over any element: a NaN
// `value` stays, a NaN bound holds nothing, a zero equal to a bound keeps its own sign, and `high` is the result
// where `low` exceeds it. Force-inlined under every inline policy: over a floating-point element the body is the FP
// maximum and minimum instructions, which translation units of two floating-point models must not share out of line.
template<typename T>
TDM_FORCE_INLINE T clamp(const T& value, const T& low, const T& high) {
    const T raised = impl::select(value < low, low, value);
    return impl::select(high < raised, high, raised);
}

template<typename T>
TDM_FORCE_INLINE quat<T> conjugate(const quat<T>& q) {
    return quat<T>{-q.x, -q.y, -q.z, q.w};
}

template<typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, quat<T>>::type inverse(const quat<T>& q) {
    return conjugate(q) * (T{static_cast<typename element<T>::type>(1.0)} / q.length2());
}

template<typename T>
TDM_FORCE_INLINE quat<T> lerp(const quat<T>& q1, const quat<T>& q2, T t) {
    return q1 * (T{static_cast<typename element<T>::type>(1.0)} - t) + q2 * t;
}

// The arc a spherical interpolation walks from q1 to q2.
enum class arc_policy {
    // The shorter of the two: q2 is taken from q1's hemisphere, negated where their dot is negative, so the two
    // rotations interpolate the short way round whichever hemisphere each was given in.
    shorter,
    // The arc the two quaternions span as given, no hemisphere flip, so an obtuse pair walks the long way round;
    // a pair within an epsilon of antipodal, whose long way has no plane, takes q2 negated and the linear arm. The
    // inputs are unit quaternions, each component rounded from its unit value, not records whose squared length
    // merely rounds to one: the angle is read from their chord, and near the antipode the plane is set by the small
    // components alone, whose error the interpolation magnifies by the reciprocal of the chord.
    given
};

namespace impl {

// Both arms of the flip and of the near-identity case are selected, not branched; the trigonometric arm takes a
// clamped cosine and a unit divisor where the linear arm is selected, so it raises nothing there.
template<typename T, arc_policy P>
TDM_FORCE_INLINE typename std::enable_if<P == arc_policy::shorter, quat<T>>::type slerp(const quat<T>& q1,
                                                                                        const quat<T>& q2,
                                                                                        T t) {
    using E = typename element<T>::type;
    const T zero = {};
    const T one{static_cast<E>(1.0)};
    const T epsilon{std::numeric_limits<E>::epsilon()};
    const T dotted = dot(q1, q2);
    const auto flipped = dotted < zero;
    const T costheta = impl::select(flipped, -dotted, dotted);
    const quat<T> tmp{impl::select(flipped, -q2.x, q2.x),
                      impl::select(flipped, -q2.y, q2.y),
                      impl::select(flipped, -q2.z, q2.z),
                      impl::select(flipped, -q2.w, q2.w)};
    const auto linear = costheta > (one - epsilon);
    const T theta = impl::acos(impl::select(linear, one, costheta));
    const T rsintheta = one / impl::select(linear, one, impl::sin(theta));
    const T t1 = impl::select(linear, one - t, impl::sin((one - t) * theta) * rsintheta);
    const T t2 = impl::select(linear, t, impl::sin(t * theta) * rsintheta);
    return q1 * t1 + tmp * t2;
}

// The angle is read from the chord to the nearer of q2 and its antipode, not from the acos of the dot, whose
// half-ulp is 7 percent of the divisor's sine at the antipodal cut. An obtuse pair takes pi less the angle of its
// chord to the antipode, its own chord being near two, where the arcsine has no accuracy. A squared chord under
// epsilon is a coincident pair: the nearer end and the linear weights, so no sine of zero or pi divides. The arcsine
// is the TDM_ENABLE_FAST_ASIN knob's.
template<typename T, arc_policy P>
TDM_FORCE_INLINE typename std::enable_if<P == arc_policy::given, quat<T>>::type slerp(const quat<T>& q1, const quat<T>& q2, T t) {
    using E = typename element<T>::type;
    const T zero = {};
    const T one{static_cast<E>(1.0)};
    const T half{static_cast<E>(0.5)};
    const T half_pi{static_cast<E>(0.5 * pi())};
    const T epsilon{std::numeric_limits<E>::epsilon()};
    const T dotted = dot(q1, q2);
    const T nearer = impl::select(dotted < zero, -one, one);
    const quat<T> chord = q1 - q2 * nearer;
    const T chord2 = chord.length2();
    const T unflipped = impl::select(chord2 < epsilon, nearer, dotted);
    const T flip = impl::select(unflipped < -(one - epsilon), -one, one);
    const T costheta = unflipped * flip;
    const auto linear = costheta > (one - epsilon);
    const T half_chord = impl::sqrt(chord2) * half;
    T half_theta = impl::asin(impl::select(half_chord > one, one, half_chord));
    half_theta = impl::select(costheta < zero, half_pi - half_theta, half_theta);
    const T theta = half_theta + half_theta;
    const T rsintheta = one / impl::select(linear, one, impl::sin(theta));
    const T t1 = impl::select(linear, one - t, impl::sin((one - t) * theta) * rsintheta);
    const T t2 = impl::select(linear, t, impl::sin(t * theta) * rsintheta);
    return q1 * t1 + q2 * flip * t2;
}

}  // namespace impl

template<arc_policy P = arc_policy::shorter, typename T>
TDM_INLINE typename std::enable_if<is_floating_point_element<T>::value, quat<T>>::type slerp(const quat<T>& q1,
                                                                                             const quat<T>& q2,
                                                                                             T t) {
    return impl::slerp<T, P>(q1, q2, t);
}

// The twist and swing algebra. A selection evaluates both arms; an arm whose libm call or division would leave its
// domain receives a clamped argument instead, so the scalar form raises nothing where it raised nothing before.
namespace impl {

template<typename T>
TDM_FORCE_INLINE T component(const quat<T>& q, dim_t axis) {
    return (axis == 0u) ? q.x : ((axis == 1u) ? q.y : q.z);
}

template<typename T>
TDM_FORCE_INLINE quat<T> about(dim_t axis, const T& along, const T& w) {
    const T zero = {};
    return quat<T>{(axis == 0u) ? along : zero, (axis == 1u) ? along : zero, (axis == 0u || axis == 1u) ? zero : along, w};
}

}  // namespace impl

// The twist angle of a rotation about the coordinate axis `axis` (0, 1 or 2), in (-pi, pi] with zero and a half
// turn positive, the same from either hemisphere; zero where the axis component and the scalar part both vanish.
template<typename T>
TDM_INLINE typename std::enable_if<is_floating_point_element<T>::value, rad<T>>::type twist_angle(const quat<T>& q, dim_t axis) {
    using E = typename element<T>::type;
    const T zero = {};
    const T half_turn{static_cast<E>(pi())};
    const T full_turn = T{static_cast<E>(2.0)} * half_turn;
    const T component = impl::component(q, axis);
    T theta = T{static_cast<E>(2.0)} * impl::atan2(component, q.w);
    theta = impl::select(theta > half_turn, theta - full_turn, impl::select(theta <= -half_turn, theta + full_turn, theta));
    return rad<T>{impl::select(component == zero, impl::select(q.w == zero, zero, theta), theta)};
}

// The twist of a rotation about the coordinate axis `axis` as a unit quaternion: its component along the axis with
// the scalar part, normalized; the identity where both vanish.
template<typename T>
TDM_INLINE typename std::enable_if<is_floating_point_element<T>::value, quat<T>>::type twist(const quat<T>& q, dim_t axis) {
    using E = typename element<T>::type;
    const T zero = {};
    const T one{static_cast<E>(1.0)};
    const T component = impl::component(q, axis);
    const T length2 = component * component + q.w * q.w;
    const auto degenerate = length2 == zero;
    const T scale = one / impl::sqrt(impl::select(degenerate, one, length2));
    return impl::about(axis, impl::select(degenerate, zero, component * scale), impl::select(degenerate, one, q.w * scale));
}

// The rotation by `angle` about the coordinate axis `axis`.
template<typename T>
TDM_INLINE typename std::enable_if<is_floating_point_element<T>::value, quat<T>>::type rotation_about(dim_t axis, rad<T> angle) {
    const T half = T{static_cast<typename element<T>::type>(0.5)} * angle.value;
    return impl::about(axis, impl::sin(half), impl::cos(half));
}

// A unit rotation raised to the power `fraction`: the same axis, the angle scaled, along the shorter arc as slerp
// from the rotation to the identity would walk it (the hemisphere with a non-negative scalar part; at an exact half
// turn, where q and -q both have a zero scalar part, the input's hemisphere stands and q and -q raise to opposite
// rotations, as slerp's do). Near the identity the rotation itself scales, as slerp's degenerate branch does.
// `fraction` is a weight in [0, 1]: the linear arm's `(1 - fraction) + w * fraction` is exact there and cancels for
// a magnitude beyond float's integer range. The scalar form branches, so acos, sqrt, sin and cos run on the
// trigonometric arm only; the form over a wider vector selects, both arms evaluated element for element over the same
// operations in the same order, so the two agree to the bit; the form over a vector that is not wide branches as the
// scalar form does, on the element `value` reads, with the arm's arithmetic its own: a call into the scalar form
// would be one symbol under every FP model of the vector type, and so would an element-typed body of TDM's that
// carries arithmetic (MSVC emits an instantiated inline body as a COMDAT whether or not every call was inlined), so
// the square root, the one forwarder whose body is an instruction rather than a libm call, goes through the vector type.
template<typename T>
TDM_INLINE typename std::enable_if<is_scalar_element<T>::value && is_floating_point_element<T>::value, quat<T>>::type
pow(const quat<T>& q, const T& fraction) {
    const T zero = {};
    const T one{static_cast<T>(1.0)};
    const quat<T> base = (q.w < zero) ? -q : q;
    if (base.w > (one - std::numeric_limits<T>::epsilon())) {
        return quat<T>{base.x * fraction, base.y * fraction, base.z * fraction, (one - fraction) + base.w * fraction};
    }
    const T half_angle = impl::acos(base.w);
    const T scale = impl::sin(fraction * half_angle) / impl::sqrt(one - base.w * base.w);
    return quat<T>{base.x * scale, base.y * scale, base.z * scale, impl::cos(fraction * half_angle)};
}

template<typename T>
TDM_INLINE typename std::enable_if<!is_scalar_element<T>::value && !element<T>::wide && is_floating_point_element<T>::value,
                                   quat<T>>::type
pow(const quat<T>& q, const T& fraction) {
    using E = typename element<T>::type;
    const E zero = {};
    const E one{static_cast<E>(1.0)};
    const E f = impl::value(fraction);
    const quat<E> scalar{impl::value(q.x), impl::value(q.y), impl::value(q.z), impl::value(q.w)};
    const quat<E> base = (scalar.w < zero) ? -scalar : scalar;
    if (base.w > (one - std::numeric_limits<E>::epsilon())) {
        return quat<T>{T{base.x * f}, T{base.y * f}, T{base.z * f}, T{(one - f) + base.w * f}};
    }
    const E half_angle = impl::acos(base.w);
    const E scale = impl::sin(f * half_angle) / impl::value(impl::sqrt(T{one - base.w * base.w}));
    return quat<T>{T{base.x * scale}, T{base.y * scale}, T{base.z * scale}, T{impl::cos(f * half_angle)}};
}

template<typename T>
TDM_INLINE typename std::enable_if<element<T>::wide && is_floating_point_element<T>::value, quat<T>>::type
pow(const quat<T>& q, const T& fraction) {
    using E = typename element<T>::type;
    const T zero = {};
    const T one{static_cast<E>(1.0)};
    const auto flipped = q.w < zero;
    const quat<T> base{impl::select(flipped, -q.x, q.x),
                       impl::select(flipped, -q.y, q.y),
                       impl::select(flipped, -q.z, q.z),
                       impl::select(flipped, -q.w, q.w)};
    const auto near_identity = base.w > (one - T{std::numeric_limits<E>::epsilon()});
    const T w = impl::select(near_identity, one, base.w);
    const T half_angle = impl::acos(w);
    const T sin_half = impl::sqrt(one - w * w);
    const T scale = impl::sin(fraction * half_angle) / impl::select(near_identity, one, sin_half);
    return quat<T>{impl::select(near_identity, base.x * fraction, base.x * scale),
                   impl::select(near_identity, base.y * fraction, base.y * scale),
                   impl::select(near_identity, base.z * fraction, base.z * scale),
                   impl::select(near_identity, (one - fraction) + base.w * fraction, impl::cos(fraction * half_angle))};
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<C, R, T> transpose(const mat<R, C, T>& m) {
    mat<C, R, T> ret;
    for (dim_t ci = {}; ci < C; ++ci) {
        ret[ci] = m.column(ci);
    }
    return ret;
}

namespace impl {

#pragma push_macro("minor")
#undef minor

template<dim_t N, typename T>
TDM_INLINE mat<N - 1, N - 1, T> minor(const mat<N, N, T>& input, dim_t i, dim_t j) {
    mat<N - 1, N - 1, T> output;
    for (dim_t outRow = {}, inRow = {}; inRow < N; ++inRow) {
        if (inRow == i) {
            continue;
        }
        for (dim_t outCol = {}, inCol = {}; inCol < N; ++inCol) {
            if (inCol == j) {
                continue;
            }
            output(outRow, outCol) = input(inRow, inCol);
            ++outCol;
        }
        ++outRow;
    }
    return output;
}

template<typename T>
TDM_FORCE_INLINE T determinant(const mat<1, 1, T>& m) {
    return m(0, 0);
}

// Cofactor expansion along the first row, unrolled over N at compile time: no float result crosses a call boundary, which
// an x86 caller would otherwise read back from the x87 stack at extended precision and round differently.
template<dim_t N, typename T>
TDM_FORCE_INLINE T determinant(const mat<N, N, T>& m) {
    T result = {};
    T cofactor_sign{static_cast<typename element<T>::type>(1)};
    for (dim_t j = {}; j < N; ++j) {
        result += (cofactor_sign * m(0, j) * impl::determinant(impl::minor(m, 0, j)));
        cofactor_sign = -cofactor_sign;
    }
    return result;
}

template<typename T>
TDM_INLINE mat<1, 1, T> adjoint(const mat<1, 1, T>& /*unused*/) {
    mat<1, 1, T> one;
    one(0, 0) = T{static_cast<typename element<T>::type>(1)};
    return one;
}

template<dim_t N, typename T>
TDM_INLINE mat<N, N, T> adjoint(const mat<N, N, T>& m) {
    mat<N, N, T> result;
    for (dim_t row = {}; row < N; ++row) {
        for (dim_t col = {}; col < N; ++col) {
            const T cofactor_sign{static_cast<typename element<T>::type>(((row + col) % 2u == 0u) ? 1 : -1)};
            result(col, row) = (cofactor_sign * impl::determinant(impl::minor(m, row, col)));
        }
    }
    return result;
}

#pragma pop_macro("minor")

}  // namespace impl

template<dim_t N, typename T>
TDM_FORCE_INLINE T determinant(const mat<N, N, T>& m) {
    return impl::determinant(m);
}

// A singular matrix inverts to zero; the division takes a unit divisor there, so it raises nothing. Over a
// floating-point element only, as length and normalize are: the quotient of adjoint and determinant is exact over the
// integers for a unimodular matrix alone and truncates otherwise, and the cofactor minors overflow an integral element
// before the matrix is large.
template<dim_t N, typename T>
TDM_INLINE typename std::enable_if<is_floating_point_element<T>::value, mat<N, N, T>>::type inverse(const mat<N, N, T>& m) {
    const T zero = {};
    const T det = determinant(m);
    const auto singular = det == zero;
    const T divisor = impl::select(singular, T{static_cast<typename element<T>::type>(1)}, det);
    const mat<N, N, T> adj = impl::adjoint(m);
    mat<N, N, T> inv;
    for (dim_t row = {}; row < m.rows(); ++row) {
        for (dim_t col = {}; col < m.columns(); ++col) {
            inv(row, col) = impl::select(singular, zero, adj(row, col) / divisor);
        }
    }
    return inv;
}

template<dim_t N, typename T>
TDM_FORCE_INLINE T trace(const mat<N, N, T>& m) {
    T trace = {};
    for (dim_t row = {}; row < m.rows(); ++row) {
        trace += m(row, row);
    }
    return trace;
}

// Scalar by construction: the pivot choice is per-element control flow, which no element-wise selection expresses.
namespace lu {

// Based on the algorithms found in :
// Numerical Recipes in C - The Art of Scientific Computing - Second Edition
// Over a floating-point scalar only, as inverse is: the reciprocal of a row's largest entry, the pivot floor of 1e-20
// and the quotients of the substitution truncate in an integral element.

template<dim_t N, typename T>
TDM_INLINE typename std::enable_if<is_scalar_element<T>::value && is_floating_point_element<T>::value, bool>::type
decompose(mat<N, N, T>& a, vec<N, dim_t>& permute) {
    constexpr T absmin = static_cast<T>(1.0e-20);

    vec<N, T> scale;

    for (dim_t i = {}; i < N; ++i) {
        T rowMax = {};
        for (dim_t j = {}; j < N; ++j) {
            rowMax = std::max(rowMax, std::abs(a(i, j)));
        }

        if (rowMax == static_cast<T>(0.0)) {
            return false;
        }
        scale[i] = static_cast<T>(1.0) / rowMax;
    }

    for (dim_t j = {}; j < N; ++j) {
        for (dim_t i = {}; i < j; ++i) {
            T sum = a(i, j);
            for (dim_t k = {}; k < i; ++k) {
                sum -= a(i, k) * a(k, j);
            }
            a(i, j) = sum;
        }

        dim_t iMax = {};
        T colMax = {};
        for (dim_t i = j; i < N; ++i) {
            T sum = a(i, j);
            for (dim_t k = {}; k < j; ++k) {
                sum -= a(i, k) * a(k, j);
            }
            a(i, j) = sum;

            const T temp = scale[i] * std::abs(sum);
            if (temp >= colMax) {
                colMax = temp;
                iMax = i;
            }
        }

        if (j != iMax) {
            for (dim_t k = {}; k < N; ++k) {
                std::swap(a(iMax, k), a(j, k));
            }
            scale[iMax] = scale[j];
        }

        permute[j] = iMax;

        if (a[j][j] == static_cast<T>(0.0)) {
            a[j][j] = absmin;
        }

        if (j != (N - 1)) {
            const T temp = static_cast<T>(1.0) / a(j, j);
            for (dim_t i = j + 1; i < N; ++i) {
                a(i, j) *= temp;
            }
        }
    }

    return true;
}

template<dim_t N, typename T>
TDM_INLINE typename std::enable_if<is_scalar_element<T>::value && is_floating_point_element<T>::value>::type
substitute(const mat<N, N, T>& a, const vec<N, dim_t>& permute, vec<N, T>& b) {
    dim_t ii = {};
    for (dim_t i = {}; i < N; ++i) {
        const dim_t ip = permute[i];
        T sum = b[ip];
        b[ip] = b[i];
        if (ii) {
            for (dim_t j = (ii - 1); j < i; ++j) {
                sum -= a(i, j) * b[j];
            }
        } else if (sum != static_cast<T>(0.0)) {
            ii = i + 1;
        }
        b[i] = sum;
    }

    for (dim_t ipo = N; ipo > 0; --ipo) {
        const dim_t i = ipo - 1;
        T sum = b[i];
        for (dim_t j = i + 1; j < N; ++j) {
            sum -= a(i, j) * b[j];
        }
        b[i] = sum / a(i, i);
    }
}

template<dim_t N, typename T>
TDM_INLINE typename std::enable_if<is_scalar_element<T>::value && is_floating_point_element<T>::value, mat<N, N, T>>::type
inverse(mat<N, N, T> m) {
    vec<N, dim_t> permute;
    if (!decompose(m, permute)) {
        return {};
    }

    mat<N, N, T> inv;
    for (dim_t j = {}; j < N; ++j) {
        vec<N, T> col;
        col[j] = static_cast<T>(1.0);
        substitute(m, permute, col);
        for (dim_t i = {}; i < N; ++i) {
            inv[i][j] = col[i];
        }
    }
    return inv;
}

}  // namespace lu

}  // namespace tdm
