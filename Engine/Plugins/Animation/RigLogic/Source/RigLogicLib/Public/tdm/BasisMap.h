// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "tdm/Computations.h"
#include "tdm/CoordSys.h"
#include "tdm/Quat.h"
#include "tdm/Transforms.h"
#include "tdm/Types.h"

namespace tdm {

// Yielded for every invalid input; never rot_seq_valid.
constexpr rot_seq rot_seq_invalid = static_cast<rot_seq>(6);

namespace impl {

// Axis order per rot_seq, indexed by enumerator value.
constexpr dim_t rot_seq_axes[6][3] = {
    {0u, 1u, 2u},
    {0u, 2u, 1u},
    {1u, 0u, 2u},
    {1u, 2u, 0u},
    {2u, 0u, 1u},
    {2u, 1u, 0u}
};

// Inverse of rot_seq_axes, indexed [a0][a1][a2].
constexpr rot_seq rot_seq_by_axes[3][3][3] = {
    {{rot_seq_invalid, rot_seq_invalid, rot_seq_invalid},
     {rot_seq_invalid, rot_seq_invalid, rot_seq::xyz},
     {rot_seq_invalid, rot_seq::xzy, rot_seq_invalid}   },
    {{rot_seq_invalid, rot_seq_invalid, rot_seq::yxz},
     {rot_seq_invalid, rot_seq_invalid, rot_seq_invalid},
     {rot_seq::yzx, rot_seq_invalid, rot_seq_invalid}   },
    {{rot_seq_invalid, rot_seq::zxy, rot_seq_invalid},
     {rot_seq::zyx, rot_seq_invalid, rot_seq_invalid},
     {rot_seq_invalid, rot_seq_invalid, rot_seq_invalid}}
};

}  // namespace impl

constexpr bool rot_seq_valid(rot_seq seq) {
    return seq >= rot_seq::xyz && seq <= rot_seq::zyx;
}

// Precondition: rot_seq_valid(seq), position < 3.
constexpr dim_t rot_seq_axis(rot_seq seq, dim_t position) {
    return impl::rot_seq_axes[static_cast<dim_t>(seq)][position];
}

// Precondition: every axis < 3.
constexpr rot_seq rot_seq_of(dim_t a0, dim_t a1, dim_t a2) {
    return impl::rot_seq_by_axes[a0][a1][a2];
}

namespace impl {

constexpr bool rot_seq_pinned(rot_seq seq, dim_t a0, dim_t a1, dim_t a2) {
    return rot_seq_axis(seq, 0u) == a0 && rot_seq_axis(seq, 1u) == a1 && rot_seq_axis(seq, 2u) == a2 &&
           rot_seq_of(a0, a1, a2) == seq;
}

}  // namespace impl

static_assert(impl::rot_seq_pinned(rot_seq::xyz, 0u, 1u, 2u), "rot_seq::xyz rotates its axes in that order");
static_assert(impl::rot_seq_pinned(rot_seq::xzy, 0u, 2u, 1u), "rot_seq::xzy rotates its axes in that order");
static_assert(impl::rot_seq_pinned(rot_seq::yxz, 1u, 0u, 2u), "rot_seq::yxz rotates its axes in that order");
static_assert(impl::rot_seq_pinned(rot_seq::yzx, 1u, 2u, 0u), "rot_seq::yzx rotates its axes in that order");
static_assert(impl::rot_seq_pinned(rot_seq::zxy, 2u, 0u, 1u), "rot_seq::zxy rotates its axes in that order");
static_assert(impl::rot_seq_pinned(rot_seq::zyx, 2u, 1u, 0u), "rot_seq::zyx rotates its axes in that order");

// Precondition: every target_axis < 3.
constexpr rot_seq remapped_sequence(const dim_t (&target_axis)[3], rot_seq src) {
    return rot_seq_valid(src) ? rot_seq_of(target_axis[rot_seq_axis(src, 0u)],
                                           target_axis[rot_seq_axis(src, 1u)],
                                           target_axis[rot_seq_axis(src, 2u)])
                              : rot_seq_invalid;
}

namespace impl {

template<typename T>
TDM_FORCE_INLINE void target_axes(const mat3<T>& c, dim_t (&target_axis)[3]) {
    for (dim_t u = 0u; u < 3u; ++u) {
        target_axis[u] = 0u;
        for (dim_t k = 0u; k < 3u; ++k) {
            if (c[u][k] != static_cast<T>(0)) {
                target_axis[u] = k;
            }
        }
    }
}

}  // namespace impl

// The one sequence a conversion src -> dst writes: conjugating an elementary rotation about axis u by the signed
// permutation C gives the elementary rotation about target_axis[u] with the angle scaled by det(C) * C[u][target_axis[u]],
// so Euler triples map linearly and only their sequence changes; any other destination sequence is a nonlinear
// re-expression that does not distribute over summed deltas. Invalid input yields rot_seq_invalid.
template<typename T>
TDM_FORCE_INLINE rot_seq detect_rotation_sequence(const coord_sys& src, rot_seq src_seq, const coord_sys& dst) {
    if (!src.valid<T>() || !dst.valid<T>() || !rot_seq_valid(src_seq)) {
        return rot_seq_invalid;
    }
    dim_t target_axis[3];
    impl::target_axes(change_of_basis<T>(src, dst), target_axis);
    return remapped_sequence(target_axis, src_seq);
}

namespace impl {

// A cell of a signed permutation read as a factor: exactly +1 or -1, or none for any other value (the zero cell a
// non-permutation or a degenerate frame yields), which valid() refuses.
template<typename T>
constexpr sign signof(T value) {
    return value == static_cast<T>(1) ? sign::positive : (value == static_cast<T>(-1) ? sign::negative : sign::none);
}

}  // namespace impl

// Signed axis permutation between two frames: source axis u lands on target_axis[u] with the sign of that cell of C.
// Positions and directions take axis_signs (length is preserved, no renormalization); Euler components take
// rotation_signs; quaternion imaginary parts take quaternion_signs (w invariant, no rot_sign: a quaternion is the
// rotation itself, rot_sign is a convention of its Euler reading); scales permute unsigned.
struct basis_map {
    dim_t target_axis[3];      // destination axis of each source axis, e.g. {1, 2, 0} for x->y, y->z, z->x
    sign axis_signs[3];        // C[u][target_axis[u]], e.g. {positive, negative, positive}
    sign determinant;          // det(C), negative where handedness changes
    sign rotation_signs[3];    // determinant * axis_signs[u] * src_sign[u] * dst_sign[target_axis[u]]
    sign quaternion_signs[3];  // determinant * axis_signs[u]

    TDM_FORCE_INLINE basis_map() :
        target_axis{},
        axis_signs{},
        determinant{},
        rotation_signs{},
        quaternion_signs{} {
    }

    // The two sequences name the permutation - a rotation sequence is a permutation of the three axes, so the axis
    // rotated k-th in src_seq lands on the axis rotated k-th in dst_seq - and the matrix supplies the signs alone.
    // Where `c` disagrees with that permutation the read cell is 0 and valid() refuses: a dst_seq the frames cannot
    // yield gives an invalid map, never a wrong one. An invalid sequence leaves target_axis all zero, which valid()
    // refuses too. Precondition: `c` is a signed permutation (the change_of_basis of two valid frames).
    template<typename T>
    TDM_FORCE_INLINE
    basis_map(const mat3<T>& c, rot_seq src_seq, rot_seq dst_seq, const rot_sign& src_signs, const rot_sign& dst_signs) :
        target_axis{},
        axis_signs{},
        determinant{impl::signof(tdm::determinant(c))},
        rotation_signs{},
        quaternion_signs{} {
        if (!rot_seq_valid(src_seq) || !rot_seq_valid(dst_seq)) {
            return;
        }
        for (dim_t k = 0u; k < 3u; ++k) {
            target_axis[rot_seq_axis(src_seq, k)] = rot_seq_axis(dst_seq, k);
        }
        const sign src_sign[3] = {src_signs.x, src_signs.y, src_signs.z};
        const sign dst_sign[3] = {dst_signs.x, dst_signs.y, dst_signs.z};
        for (dim_t u = 0u; u < 3u; ++u) {
            axis_signs[u] = impl::signof(c[u][target_axis[u]]);
            quaternion_signs[u] = determinant * axis_signs[u];
            rotation_signs[u] = quaternion_signs[u] * src_sign[u] * dst_sign[target_axis[u]];
        }
    }

    template<typename T>
    TDM_FORCE_INLINE static basis_map from(const coord_sys& src,
                                           rot_seq src_seq,
                                           const rot_sign& src_signs,
                                           const coord_sys& dst,
                                           rot_seq dst_seq,
                                           const rot_sign& dst_signs) {
        return basis_map{change_of_basis<T>(src, dst), src_seq, dst_seq, src_signs, dst_signs};
    }

    // Off-target cells of a hand-built matrix are not inspected; the matrix constructor's precondition covers them.
    TDM_FORCE_INLINE bool valid() const {
        return target_axis[0] != target_axis[1] && target_axis[1] != target_axis[2] && target_axis[0] != target_axis[2] &&
               axis_signs[0] != sign::none && axis_signs[1] != sign::none && axis_signs[2] != sign::none;
    }
};

TDM_FORCE_INLINE bool operator==(const basis_map& lhs, const basis_map& rhs) {
    bool same = lhs.determinant == rhs.determinant;
    for (dim_t u = 0u; u < 3u; ++u) {
        same = same && lhs.target_axis[u] == rhs.target_axis[u] && lhs.axis_signs[u] == rhs.axis_signs[u] &&
               lhs.rotation_signs[u] == rhs.rotation_signs[u] && lhs.quaternion_signs[u] == rhs.quaternion_signs[u];
    }
    return same;
}

TDM_FORCE_INLINE bool operator!=(const basis_map& lhs, const basis_map& rhs) {
    return !(lhs == rhs);
}

// Each component is copied or negated by its sign, never multiplied, so any element type with a unary minus remaps
// exactly: subnormals (also under FTZ/DAZ), signed zeros and NaN payloads survive a remap and its inverse bit for bit.
// The negation is a statement, not a conditional expression: MSVC compiles `cond ? -v : v` over a vector element through
// two stack slots and a pointer select (a store and a reload per component), the statement form through the register.
template<typename T>
TDM_FORCE_INLINE vec3<T> remap_position(const vec3<T>& pos, const basis_map& m) {
    vec3<T> out = {};
    for (dim_t u = 0u; u < 3u; ++u) {
        T value = pos[u];
        if (m.axis_signs[u] == sign::negative) {
            value = -value;
        }
        out[m.target_axis[u]] = value;
    }
    return out;
}

template<typename T>
TDM_FORCE_INLINE vec3<T> remap_direction(const vec3<T>& dir, const basis_map& m) {
    return remap_position(dir, m);
}

template<typename T>
TDM_FORCE_INLINE vec3<T> remap_scale(const vec3<T>& scale, const basis_map& m) {
    vec3<T> out = {};
    for (dim_t u = 0u; u < 3u; ++u) {
        out[m.target_axis[u]] = scale[u];
    }
    return out;
}

template<typename T>
TDM_FORCE_INLINE vec3<T> remap_rotation(const vec3<T>& euler, const basis_map& m) {
    vec3<T> out = {};
    for (dim_t u = 0u; u < 3u; ++u) {
        T value = euler[u];
        if (m.rotation_signs[u] == sign::negative) {
            value = -value;
        }
        out[m.target_axis[u]] = value;
    }
    return out;
}

template<typename T>
TDM_FORCE_INLINE quat<T> remap_rotation(const quat<T>& q, const basis_map& m) {
    const vec3<T> in{q.x, q.y, q.z};
    vec3<T> out = {};
    for (dim_t u = 0u; u < 3u; ++u) {
        T value = in[u];
        if (m.quaternion_signs[u] == sign::negative) {
            value = -value;
        }
        out[m.target_axis[u]] = value;
    }
    return quat<T>{out[0], out[1], out[2], q.w};
}

}  // namespace tdm
