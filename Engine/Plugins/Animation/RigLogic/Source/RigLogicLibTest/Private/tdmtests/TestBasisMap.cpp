// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "tdmtests/Defs.h"
#include "tdmtests/Helpers.h"

#include "tdm/TDM.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#if defined(_M_X64) || defined(_M_IX86) || defined(__SSE__)
    #ifdef _MSC_VER
        #pragma warning(push)
        #pragma warning(disable : 4365 4987)
    #endif
    #include <xmmintrin.h>
    #ifdef _MSC_VER
        #pragma warning(pop)
    #endif
    #define TDMTESTS_HAS_MXCSR
#endif

namespace {

constexpr tdm::rot_sign signs_positive{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};
constexpr tdm::rot_sign signs_negative{tdm::rot_dir::negative, tdm::rot_dir::negative, tdm::rot_dir::negative};
constexpr tdm::rot_sign signs_mixed{tdm::rot_dir::positive, tdm::rot_dir::negative, tdm::rot_dir::positive};
// Value-initialized: the signs of a unit that authored none.
constexpr tdm::rot_sign signs_unset{};

constexpr tdm::rot_seq all_sequences[] =
    {tdm::rot_seq::xyz, tdm::rot_seq::xzy, tdm::rot_seq::yxz, tdm::rot_seq::yzx, tdm::rot_seq::zxy, tdm::rot_seq::zyx};

constexpr tdm::coord_sys reference_cs{tdm::axis_dir::right, tdm::axis_dir::up, tdm::axis_dir::front};
// The reference frame, each of its single-axis flips, its five other axis permutations, a flipped permutation and
// the all-flipped frame: every pair among them covers orientation-preserving and handedness-changing maps.
constexpr tdm::coord_sys frames[] = {
    reference_cs,
    {tdm::axis_dir::left,  tdm::axis_dir::up,    tdm::axis_dir::front},
    {tdm::axis_dir::right, tdm::axis_dir::down,  tdm::axis_dir::front},
    {tdm::axis_dir::right, tdm::axis_dir::up,    tdm::axis_dir::back },
    {tdm::axis_dir::right, tdm::axis_dir::front, tdm::axis_dir::up   },
    {tdm::axis_dir::up,    tdm::axis_dir::right, tdm::axis_dir::front},
    {tdm::axis_dir::front, tdm::axis_dir::right, tdm::axis_dir::up   },
    {tdm::axis_dir::up,    tdm::axis_dir::front, tdm::axis_dir::right},
    {tdm::axis_dir::front, tdm::axis_dir::up,    tdm::axis_dir::right},
    {tdm::axis_dir::down,  tdm::axis_dir::left,  tdm::axis_dir::front},
    {tdm::axis_dir::left,  tdm::axis_dir::down,  tdm::axis_dir::back }
};

constexpr tdm::dim_t frame_count = sizeof(frames) / sizeof(frames[0]);

constexpr tdm::rot_sign all_signs[] = {signs_positive, signs_negative, signs_mixed};

constexpr const char* sequence_names[] = {"xyz", "xzy", "yxz", "yzx", "zxy", "zyx"};

std::string signs_name(const tdm::rot_sign& signs) {
    const char marks[] = {signs.x == tdm::rot_dir::positive ? '+' : '-',
                          signs.y == tdm::rot_dir::positive ? '+' : '-',
                          signs.z == tdm::rot_dir::positive ? '+' : '-',
                          '\0'};
    return marks;
}

// Names a loop cell by its frames[] indices, sequence and sign conventions, so a failing assertion says which one broke.
std::string cell(const tdm::coord_sys& src, const tdm::coord_sys& dst) {
    return "src " + std::to_string(&src - frames) + " dst " + std::to_string(&dst - frames);
}

std::string cell(const tdm::coord_sys& src, const tdm::coord_sys& dst, tdm::rot_seq seq) {
    return cell(src, dst) + " seq " + sequence_names[static_cast<tdm::dim_t>(seq)];
}

std::string cell(const tdm::coord_sys& src, const tdm::coord_sys& dst, tdm::rot_seq seq, const tdm::rot_sign& src_signs) {
    return cell(src, dst, seq) + " signs " + signs_name(src_signs);
}

std::string cell(const tdm::coord_sys& src,
                 const tdm::coord_sys& dst,
                 tdm::rot_seq seq,
                 const tdm::rot_sign& src_signs,
                 const tdm::rot_sign& dst_signs) {
    return cell(src, dst, seq, src_signs) + "->" + signs_name(dst_signs);
}

template<typename T>
bool bits_equal(const tdm::vec3<T>& lhs, const tdm::vec3<T>& rhs) {
    return std::memcmp(lhs.values, rhs.values, sizeof(lhs.values)) == 0;
}

template<typename T>
bool bits_equal(const tdm::quat<T>& lhs, const tdm::quat<T>& rhs) {
    const T l[4] = {lhs.x, lhs.y, lhs.z, lhs.w};
    const T r[4] = {rhs.x, rhs.y, rhs.z, rhs.w};
    return std::memcmp(l, r, sizeof(l)) == 0;
}

tdm::sign signof(float value) {
    return value == 1.0f ? tdm::sign::positive : (value == -1.0f ? tdm::sign::negative : tdm::sign::none);
}

tdm::vec3<double> widened(const tdm::fvec3& v) {
    return tdm::vec3<double>{static_cast<double>(v[0]), static_cast<double>(v[1]), static_cast<double>(v[2])};
}

tdm::quat<double> widened(const tdm::fquat& q) {
    return tdm::quat<double>{static_cast<double>(q.x),
                             static_cast<double>(q.y),
                             static_cast<double>(q.z),
                             static_cast<double>(q.w)};
}

template<typename T>
tdm::rad3<T> angles_of(const tdm::vec3<T>& values) {
    return tdm::rad3<T>{tdm::rad<T>{values[0]}, tdm::rad<T>{values[1]}, tdm::rad<T>{values[2]}};
}

tdm::frad3 radians_of(const tdm::fvec3& degrees) {
    return tdm::frad3{tdm::frad{tdm::fdeg{degrees[0]}}, tdm::frad{tdm::fdeg{degrees[1]}}, tdm::frad{tdm::fdeg{degrees[2]}}};
}

tdm::fvec3 values_of(const tdm::frad3& angles) {
    return tdm::fvec3{angles[0].value, angles[1].value, angles[2].value};
}

float float_of(std::uint32_t pattern) {
    float value;
    std::memcpy(&value, &pattern, sizeof(value));
    return value;
}

// Sets the x86 FTZ and DAZ bits for its scope; elsewhere the scope is a no-op and the sNaN probes still bite.
struct flush_to_zero_scope {
#ifdef TDMTESTS_HAS_MXCSR
    unsigned saved;

    explicit flush_to_zero_scope(bool on) :
        saved{_mm_getcsr()} {
        const unsigned flush_bits = 0x8000u | 0x0040u;
        _mm_setcsr(on ? (saved | flush_bits) : (saved & ~flush_bits));
    }

    ~flush_to_zero_scope() {
        _mm_setcsr(saved);
    }

#else
    explicit flush_to_zero_scope(bool /*unused*/) {
    }

#endif
    flush_to_zero_scope(const flush_to_zero_scope&) = delete;
    flush_to_zero_scope& operator=(const flush_to_zero_scope&) = delete;
};

// The rotation matrix of a unit quaternion under the row-vector convention of euler2mat.
tdm::fmat3 quat_to_mat(const tdm::fquat& q) {
    const float xx = q.x * q.x;
    const float yy = q.y * q.y;
    const float zz = q.z * q.z;
    const float xy = q.x * q.y;
    const float xz = q.x * q.z;
    const float yz = q.y * q.z;
    const float wx = q.w * q.x;
    const float wy = q.w * q.y;
    const float wz = q.w * q.z;
    return tdm::fmat3{1.0f - 2.0f * (yy + zz),
                      2.0f * (xy + wz),
                      2.0f * (xz - wy),
                      2.0f * (xy - wz),
                      1.0f - 2.0f * (xx + zz),
                      2.0f * (yz + wx),
                      2.0f * (xz + wy),
                      2.0f * (yz - wx),
                      1.0f - 2.0f * (xx + yy)};
}

// The matrix alone names the permutation and the signs: the column of the one nonzero cell per row, each sign the
// value of that cell. The map built with the detected sequence must read the same permutation from the two sequences.
tdm::basis_map map_read_from_the_matrix(const tdm::fmat3& c, const tdm::rot_sign& src_signs, const tdm::rot_sign& dst_signs) {
    tdm::basis_map map{};
    const float determinant = tdm::determinant(c);
    map.determinant = signof(determinant);
    for (tdm::dim_t u = 0u; u < 3u; ++u) {
        map.target_axis[u] = 0u;
        for (tdm::dim_t k = 0u; k < 3u; ++k) {
            if (c[u][k] != 0.0f) {
                map.target_axis[u] = k;
            }
        }
    }
    const tdm::fvec3 src_sign{static_cast<float>(src_signs.x), static_cast<float>(src_signs.y), static_cast<float>(src_signs.z)};
    const tdm::fvec3 dst_sign{static_cast<float>(dst_signs.x), static_cast<float>(dst_signs.y), static_cast<float>(dst_signs.z)};
    for (tdm::dim_t u = 0u; u < 3u; ++u) {
        const float axis_sign = c[u][map.target_axis[u]];
        map.axis_signs[u] = signof(axis_sign);
        map.quaternion_signs[u] = signof(determinant * axis_sign);
        map.rotation_signs[u] = signof(determinant * axis_sign * src_sign[u] * dst_sign[map.target_axis[u]]);
    }
    return map;
}

// The same signed permutation with its signs as values of T, each component copied or negated by the sign of the
// value; the map's sign remaps must write the same bits for every element type, narrower or wider than T.
template<typename T>
struct valued_map {
    tdm::dim_t target_axis[3];
    tdm::vec3<T> axis_signs;
    T determinant;
    tdm::vec3<T> rotation_signs;
    tdm::vec3<T> quaternion_signs;

    valued_map(const tdm::mat3<T>& c,
               tdm::rot_seq src_seq,
               tdm::rot_seq dst_seq,
               const tdm::rot_sign& src_signs,
               const tdm::rot_sign& dst_signs) :
        target_axis{},
        axis_signs{},
        determinant{tdm::determinant(c)},
        rotation_signs{},
        quaternion_signs{} {
        for (tdm::dim_t k = 0u; k < 3u; ++k) {
            target_axis[tdm::rot_seq_axis(src_seq, k)] = tdm::rot_seq_axis(dst_seq, k);
        }
        const tdm::vec3<T> src_sign{static_cast<T>(src_signs.x), static_cast<T>(src_signs.y), static_cast<T>(src_signs.z)};
        const tdm::vec3<T> dst_sign{static_cast<T>(dst_signs.x), static_cast<T>(dst_signs.y), static_cast<T>(dst_signs.z)};
        for (tdm::dim_t u = 0u; u < 3u; ++u) {
            axis_signs[u] = c[u][target_axis[u]];
            quaternion_signs[u] = determinant * axis_signs[u];
            rotation_signs[u] = quaternion_signs[u] * src_sign[u] * dst_sign[target_axis[u]];
        }
    }
};

template<typename U, typename T>
tdm::vec3<U> valued_remap_position(const tdm::vec3<U>& pos, const valued_map<T>& m) {
    tdm::vec3<U> out{};
    for (tdm::dim_t u = 0u; u < 3u; ++u) {
        out[m.target_axis[u]] = (m.axis_signs[u] < static_cast<T>(0)) ? -pos[u] : pos[u];
    }
    return out;
}

template<typename U, typename T>
tdm::vec3<U> valued_remap_scale(const tdm::vec3<U>& scale, const valued_map<T>& m) {
    tdm::vec3<U> out{};
    for (tdm::dim_t u = 0u; u < 3u; ++u) {
        out[m.target_axis[u]] = scale[u];
    }
    return out;
}

template<typename U, typename T>
tdm::vec3<U> valued_remap_rotation(const tdm::vec3<U>& euler, const valued_map<T>& m) {
    tdm::vec3<U> out{};
    for (tdm::dim_t u = 0u; u < 3u; ++u) {
        out[m.target_axis[u]] = (m.rotation_signs[u] < static_cast<T>(0)) ? -euler[u] : euler[u];
    }
    return out;
}

template<typename U, typename T>
tdm::quat<U> valued_remap_rotation(const tdm::quat<U>& q, const valued_map<T>& m) {
    const tdm::vec3<U> in{q.x, q.y, q.z};
    tdm::vec3<U> out{};
    for (tdm::dim_t u = 0u; u < 3u; ++u) {
        out[m.target_axis[u]] = (m.quaternion_signs[u] < static_cast<T>(0)) ? -in[u] : in[u];
    }
    return tdm::quat<U>{out[0], out[1], out[2], q.w};
}

}  // namespace

TEST(TestBasisMap, RotSeqAxisAndRotSeqOfPinEverySequenceBothWays) {
    struct pin {
        tdm::rot_seq seq;
        tdm::dim_t axes[3];
    };
    const pin pins[] = {
        {tdm::rot_seq::xyz, {0u, 1u, 2u}},
        {tdm::rot_seq::xzy, {0u, 2u, 1u}},
        {tdm::rot_seq::yxz, {1u, 0u, 2u}},
        {tdm::rot_seq::yzx, {1u, 2u, 0u}},
        {tdm::rot_seq::zxy, {2u, 0u, 1u}},
        {tdm::rot_seq::zyx, {2u, 1u, 0u}}
    };
    for (const auto& p : pins) {
        ASSERT_EQ(tdm::rot_seq_axis(p.seq, 0u), p.axes[0]);
        ASSERT_EQ(tdm::rot_seq_axis(p.seq, 1u), p.axes[1]);
        ASSERT_EQ(tdm::rot_seq_axis(p.seq, 2u), p.axes[2]);
        ASSERT_EQ(tdm::rot_seq_of(p.axes[0], p.axes[1], p.axes[2]), p.seq);
        ASSERT_TRUE(tdm::rot_seq_valid(p.seq));
    }
    ASSERT_FALSE(tdm::rot_seq_valid(tdm::rot_seq_invalid));
    ASSERT_FALSE(tdm::rot_seq_valid(static_cast<tdm::rot_seq>(-1)));
}

TEST(TestBasisMap, DetectRotationSequenceRelabelsAlongTheTargetAxes) {
    // Pure sign flips keep the sequence.
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::xyz, frames[1]), tdm::rot_seq::xyz);
    ASSERT_EQ(tdm::detect_rotation_sequence<int>(reference_cs, tdm::rot_seq::xyz, frames[1]),
              tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::xyz, frames[1]));
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::xyz, frames[2]), tdm::rot_seq::xyz);
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::xyz, frames[3]), tdm::rot_seq::xyz);
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::xyz, frames[10]), tdm::rot_seq::xyz);
    // Each permuting frame gives the sequence whose axes are the target axes of x, y, z.
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::xyz, frames[4]), tdm::rot_seq::xzy);
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::xyz, frames[5]), tdm::rot_seq::yxz);
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::xyz, frames[6]), tdm::rot_seq::yzx);
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::xyz, frames[7]), tdm::rot_seq::zxy);
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::xyz, frames[8]), tdm::rot_seq::zyx);
    // A flipped permutation relabels like the permutation alone.
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::xyz, frames[9]), tdm::rot_seq::yxz);
    // A non-xyz source sequence relabels its own axis order: z, x, y land on z, y, x.
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::zxy, frames[5]), tdm::rot_seq::zyx);
    // The reverse conversion relabels back.
    for (const auto& dst : frames) {
        for (const auto seq : all_sequences) {
            SCOPED_TRACE(testing::Message() << "dst " << (&dst - frames) << " seq "
                                            << sequence_names[static_cast<tdm::dim_t>(seq)]);
            const auto detected = tdm::detect_rotation_sequence<float>(reference_cs, seq, dst);
            ASSERT_EQ(tdm::detect_rotation_sequence<float>(dst, detected, reference_cs), seq);
        }
    }
    // An invalid frame or an unknown sequence yields rot_seq_invalid, whatever the unknown value was.
    constexpr tdm::coord_sys degenerate_cs{tdm::axis_dir::right, tdm::axis_dir::left, tdm::axis_dir::up};
    ASSERT_FALSE(degenerate_cs.valid<float>());
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(degenerate_cs, tdm::rot_seq::xyz, frames[5]), tdm::rot_seq_invalid);
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::xyz, degenerate_cs), tdm::rot_seq_invalid);
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq_invalid, frames[5]), tdm::rot_seq_invalid);
    ASSERT_EQ(tdm::detect_rotation_sequence<float>(reference_cs, static_cast<tdm::rot_seq>(-1), frames[5]), tdm::rot_seq_invalid);
    constexpr tdm::dim_t swap_xy[3] = {1u, 0u, 2u};
    ASSERT_EQ(tdm::remapped_sequence(swap_xy, tdm::rot_seq_invalid), tdm::rot_seq_invalid);
    ASSERT_EQ(tdm::remapped_sequence(swap_xy, static_cast<tdm::rot_seq>(-1)), tdm::rot_seq_invalid);
}

TEST(TestBasisMap, TargetAxisAxisSignsAndDeterminantAgreeWithTheSignedPermutation) {
    // A single flip, a transposition (with or without a pair of flips) and a triple flip reverse orientation; the
    // identity and a 3-cycle keep it.
    const float expected[] = {1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, 1.0f, 1.0f, -1.0f, -1.0f, -1.0f};
    static_assert(sizeof(expected) / sizeof(expected[0]) == frame_count, "one expectation per frame");
    for (tdm::dim_t i = 0u; i < frame_count; ++i) {
        const auto c = tdm::change_of_basis<float>(reference_cs, frames[i]);
        const auto detected = tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::xyz, frames[i]);
        const auto map = tdm::basis_map{c, tdm::rot_seq::xyz, detected, signs_positive, signs_positive};
        ASSERT_EQ(map.determinant, signof(expected[i]));
        ASSERT_EQ(map.determinant, signof(tdm::determinant(c)));
        bool hit[3] = {false, false, false};
        for (tdm::dim_t u = 0u; u < 3u; ++u) {
            ASSERT_LT(map.target_axis[u], 3u);
            hit[map.target_axis[u]] = true;
            ASSERT_EQ(map.axis_signs[u], signof(c[u][map.target_axis[u]]));
            ASSERT_NE(map.axis_signs[u], tdm::sign::none);
            ASSERT_EQ(map.quaternion_signs[u], map.determinant * map.axis_signs[u]);
            ASSERT_EQ(map.quaternion_signs[u], signof(tdm::determinant(c) * c[u][map.target_axis[u]]));
        }
        ASSERT_TRUE(hit[0] && hit[1] && hit[2]);
        // A wider matrix carries the same cells and reads the same map.
        const auto from_wide_matrix = tdm::basis_map{tdm::change_of_basis<double>(reference_cs, frames[i]),
                                                     tdm::rot_seq::xyz,
                                                     detected,
                                                     signs_positive,
                                                     signs_positive};
        ASSERT_EQ(from_wide_matrix, map);
    }
}

TEST(TestBasisMap, TheDetectedSequenceBuildsTheMapTheMatrixAloneNames) {
    for (const auto& src : frames) {
        for (const auto& dst : frames) {
            const auto c = tdm::change_of_basis<float>(src, dst);
            for (const auto seq : all_sequences) {
                const auto detected = tdm::detect_rotation_sequence<float>(src, seq, dst);
                for (const auto& src_signs : all_signs) {
                    for (const auto& dst_signs : all_signs) {
                        SCOPED_TRACE(cell(src, dst, seq, src_signs, dst_signs));
                        const auto twin = map_read_from_the_matrix(c, src_signs, dst_signs);
                        const auto from_matrix = tdm::basis_map{c, seq, detected, src_signs, dst_signs};
                        ASSERT_TRUE(from_matrix.valid());
                        ASSERT_EQ(from_matrix, twin);
                        ASSERT_EQ(tdm::basis_map::from<float>(src, seq, src_signs, dst, detected, dst_signs), twin);
                        ASSERT_EQ(tdm::basis_map::from<double>(src, seq, src_signs, dst, detected, dst_signs), twin);
                    }
                }
            }
        }
    }
}

TEST(TestBasisMap, VectorFamiliesAgreeWithTheMatrixConversions) {
    const tdm::fvec3 vectors[] = {
        {1.5f,    -2.25f,  3.0f },
        {1e30f,   -1e-30f, 7.0f },
        {-0.125f, 0.5f,    -4.0f}
    };
    for (const auto& src : frames) {
        for (const auto& dst : frames) {
            SCOPED_TRACE(cell(src, dst));
            const auto c = tdm::change_of_basis<float>(src, dst);
            const auto detected = tdm::detect_rotation_sequence<float>(src, tdm::rot_seq::xyz, dst);
            const auto map = tdm::basis_map{c, tdm::rot_seq::xyz, detected, signs_positive, signs_positive};
            for (const auto& v : vectors) {
                ASSERT_TRUE(bits_equal(tdm::remap_position(v, map), tdm::convert_position(v, c)));
                ASSERT_TRUE(bits_equal(tdm::remap_direction(v, map), tdm::convert_direction(v, c, false)));
                ASSERT_TRUE(bits_equal(tdm::remap_scale(v, map), tdm::convert_scale(v, c, tdm::sign_policy::preserve)));
            }
        }
    }
    // The map writes each cell once and so keeps a signed zero; the matrix product adds the zero cells and loses it.
    const tdm::fvec3 negative_zero{-0.0f, 0.0f, 0.0f};
    const auto identity = tdm::change_of_basis<float>(reference_cs, reference_cs);
    const auto map = tdm::basis_map{identity, tdm::rot_seq::xyz, tdm::rot_seq::xyz, signs_positive, signs_positive};
    ASSERT_TRUE(std::signbit(tdm::remap_position(negative_zero, map)[0]));
    ASSERT_FALSE(std::signbit(tdm::convert_position(negative_zero, identity)[0]));
}

TEST(TestBasisMap, EveryFamilyRoundTripsBitExactlyThroughTheInverseMap) {
    const tdm::fvec3 vectors[] = {
        {1.5f,  -2.25f,  3.0f  },
        {0.0f,  -0.0f,   1e-30f},
        {-0.0f, 0.0f,    -0.0f },
        {1e30f, -1e-30f, 7.0f  }
    };
    const tdm::fquat quaternions[] = {
        tdm::fquat{radians_of({30.0f, -45.0f, 60.0f}), tdm::rot_seq::xyz, signs_positive},
        tdm::fquat{0.1f, -0.0f, 0.3f, 0.9f},
        tdm::fquat{-0.0f, 0.0f, -0.0f, -1.0f}
    };
    for (const auto& src : frames) {
        for (const auto& dst : frames) {
            for (const auto seq : all_sequences) {
                for (const auto& src_signs : all_signs) {
                    for (const auto& dst_signs : all_signs) {
                        SCOPED_TRACE(cell(src, dst, seq, src_signs, dst_signs));
                        const auto detected = tdm::detect_rotation_sequence<float>(src, seq, dst);
                        const auto forward = tdm::basis_map::from<float>(src, seq, src_signs, dst, detected, dst_signs);
                        const auto inverse = tdm::basis_map::from<float>(dst, detected, dst_signs, src, seq, src_signs);
                        ASSERT_TRUE(forward.valid());
                        ASSERT_TRUE(inverse.valid());
                        for (const auto& v : vectors) {
                            ASSERT_TRUE(bits_equal(tdm::remap_position(tdm::remap_position(v, forward), inverse), v));
                            ASSERT_TRUE(bits_equal(tdm::remap_direction(tdm::remap_direction(v, forward), inverse), v));
                            ASSERT_TRUE(bits_equal(tdm::remap_rotation(tdm::remap_rotation(v, forward), inverse), v));
                            ASSERT_TRUE(bits_equal(tdm::remap_scale(tdm::remap_scale(v, forward), inverse), v));
                        }
                        for (const auto& q : quaternions) {
                            ASSERT_TRUE(bits_equal(tdm::remap_rotation(tdm::remap_rotation(q, forward), inverse), q));
                        }
                    }
                }
            }
        }
    }
}

TEST(TestBasisMap, RoundTripKeepsSubnormalsSignalingNaNsAndSignedZerosUnderFlushToZero) {
    // Read through volatile so no compiler folds the roundtrip at compile time, where no FTZ/DAZ applies.
    static const volatile std::uint32_t patterns[] = {
        0x00000001u,  // smallest positive subnormal
        0x80000001u,  // smallest negative subnormal
        0x007fffffu,  // largest subnormal
        0x7f800001u,  // signaling NaN
        0xff800001u,  // negative signaling NaN
        0x80000000u,  // -0
        0x00000000u   // +0
    };
    for (const bool flush : {false, true}) {
        const flush_to_zero_scope mode{flush};
        SCOPED_TRACE(flush ? "flush to zero on" : "flush to zero off");
        for (const volatile std::uint32_t& pattern : patterns) {
            const std::uint32_t bits = pattern;
            SCOPED_TRACE(testing::Message() << "pattern " << std::hex << bits);
            const float value = float_of(bits);
            const tdm::fvec3 v{value, value, value};
            const tdm::fquat q{value, value, value, value};
            for (const auto& src : frames) {
                for (const auto& dst : frames) {
                    for (const auto& src_signs : all_signs) {
                        SCOPED_TRACE(cell(src, dst, tdm::rot_seq::xyz, src_signs, signs_mixed));
                        const auto detected = tdm::detect_rotation_sequence<float>(src, tdm::rot_seq::xyz, dst);
                        const auto forward =
                            tdm::basis_map::from<float>(src, tdm::rot_seq::xyz, src_signs, dst, detected, signs_mixed);
                        const auto inverse =
                            tdm::basis_map::from<float>(dst, detected, signs_mixed, src, tdm::rot_seq::xyz, src_signs);
                        ASSERT_TRUE(bits_equal(tdm::remap_position(tdm::remap_position(v, forward), inverse), v));
                        ASSERT_TRUE(bits_equal(tdm::remap_direction(tdm::remap_direction(v, forward), inverse), v));
                        ASSERT_TRUE(bits_equal(tdm::remap_rotation(tdm::remap_rotation(v, forward), inverse), v));
                        ASSERT_TRUE(bits_equal(tdm::remap_scale(tdm::remap_scale(v, forward), inverse), v));
                        ASSERT_TRUE(bits_equal(tdm::remap_rotation(tdm::remap_rotation(q, forward), inverse), q));
                    }
                }
            }
        }
    }
}

TEST(TestBasisMap, EveryRemapWritesTheBitsOfTheValuedSignFormForFloatAndDoubleElements) {
    const tdm::fvec3 vectors[] = {
        {1.5f,  -2.25f,  3.0f  },
        {0.0f,  -0.0f,   1e-30f},
        {-0.0f, 0.0f,    -0.0f },
        {1e30f, -1e-30f, 7.0f  }
    };
    const tdm::fquat quaternions[] = {
        tdm::fquat{radians_of({30.0f, -45.0f, 60.0f}), tdm::rot_seq::xyz, signs_positive},
        tdm::fquat{0.1f, -0.0f, 0.3f, 0.9f},
        tdm::fquat{-0.0f, 0.0f, -0.0f, -1.0f}
    };
    const tdm::rot_sign signs[] = {signs_positive, signs_negative, signs_mixed, signs_unset};
    for (const auto& src : frames) {
        for (const auto& dst : frames) {
            const auto c = tdm::change_of_basis<float>(src, dst);
            const auto wide_c = tdm::change_of_basis<double>(src, dst);
            for (const auto seq : all_sequences) {
                const auto detected = tdm::detect_rotation_sequence<float>(src, seq, dst);
                for (const auto& src_signs : signs) {
                    for (const auto& dst_signs : signs) {
                        SCOPED_TRACE(cell(src, dst, seq, src_signs, dst_signs));
                        const auto map = tdm::basis_map{c, seq, detected, src_signs, dst_signs};
                        const valued_map<float> narrow{c, seq, detected, src_signs, dst_signs};
                        const valued_map<double> wide{wide_c, seq, detected, src_signs, dst_signs};
                        for (const auto& v : vectors) {
                            const auto w = widened(v);
                            ASSERT_TRUE(bits_equal(tdm::remap_position(v, map), valued_remap_position(v, narrow)));
                            ASSERT_TRUE(bits_equal(tdm::remap_position(v, map), valued_remap_position(v, wide)));
                            ASSERT_TRUE(bits_equal(tdm::remap_position(w, map), valued_remap_position(w, wide)));
                            ASSERT_TRUE(bits_equal(tdm::remap_direction(v, map), valued_remap_position(v, narrow)));
                            ASSERT_TRUE(bits_equal(tdm::remap_direction(w, map), valued_remap_position(w, wide)));
                            ASSERT_TRUE(bits_equal(tdm::remap_scale(v, map), valued_remap_scale(v, narrow)));
                            ASSERT_TRUE(bits_equal(tdm::remap_scale(w, map), valued_remap_scale(w, wide)));
                            ASSERT_TRUE(bits_equal(tdm::remap_rotation(v, map), valued_remap_rotation(v, narrow)));
                            ASSERT_TRUE(bits_equal(tdm::remap_rotation(v, map), valued_remap_rotation(v, wide)));
                            ASSERT_TRUE(bits_equal(tdm::remap_rotation(w, map), valued_remap_rotation(w, wide)));
                            ASSERT_TRUE(
                                bits_equal(tdm::remap_rotation(angles_of(v), map), valued_remap_rotation(angles_of(v), narrow)));
                            ASSERT_TRUE(
                                bits_equal(tdm::remap_rotation(angles_of(w), map), valued_remap_rotation(angles_of(w), wide)));
                        }
                        for (const auto& q : quaternions) {
                            const auto w = widened(q);
                            ASSERT_TRUE(bits_equal(tdm::remap_rotation(q, map), valued_remap_rotation(q, narrow)));
                            ASSERT_TRUE(bits_equal(tdm::remap_rotation(q, map), valued_remap_rotation(q, wide)));
                            ASSERT_TRUE(bits_equal(tdm::remap_rotation(w, map), valued_remap_rotation(w, wide)));
                        }
                    }
                }
            }
        }
    }
}

TEST(TestBasisMap, EulerMapAgreesWithConvertRotationAsARotation) {
    const tdm::fvec3 angles[] = {
        {20.0f,  35.0f,  -50.0f},
        {-75.0f, -10.0f, 130.0f},
        {160.0f, 60.0f,  -5.0f }
    };
    for (const auto& src : frames) {
        for (const auto& dst : frames) {
            const auto c = tdm::change_of_basis<float>(src, dst);
            for (const auto seq : all_sequences) {
                for (const auto& src_signs : all_signs) {
                    for (const auto& dst_signs : all_signs) {
                        SCOPED_TRACE(cell(src, dst, seq, src_signs, dst_signs));
                        const auto detected = tdm::detect_rotation_sequence<float>(src, seq, dst);
                        const auto map = tdm::basis_map{c, seq, detected, src_signs, dst_signs};
                        for (const auto& a : angles) {
                            const auto in = radians_of(a);
                            // Unit-agnostic: mapping typed radians equals converting the mapped degrees.
                            ASSERT_TRUE(bits_equal(values_of(tdm::remap_rotation(in, map)),
                                                   values_of(radians_of(tdm::remap_rotation(a, map)))));
                            const auto conjugated = tdm::transpose(c) * tdm::euler2mat(in, seq, src_signs) * c;
                            const auto mapped = tdm::euler2mat(tdm::remap_rotation(in, map), detected, dst_signs);
                            ASSERT_MAT_NEAR(mapped, conjugated, 1e-5f);
                            const auto converted = tdm::convert_rotation(in, c, seq, src_signs, detected, dst_signs);
                            const auto reconverted = tdm::euler2mat(converted, detected, dst_signs);
                            ASSERT_MAT_NEAR(mapped, reconverted, 1e-5f);
                            // While the middle axis stays short of 90 degrees mat2euler is unambiguous and the
                            // triples agree too, not just the rotations.
                            if (std::fabs(a[tdm::rot_seq_axis(seq, 1u)]) < 90.0f) {
                                const auto converted_values = values_of(converted);
                                const auto mapped_values = values_of(tdm::remap_rotation(in, map));
                                ASSERT_VEC_NEAR(converted_values, mapped_values, 1e-5f);
                            }
                        }
                    }
                }
            }
        }
    }
}

TEST(TestBasisMap, QuaternionMapAgreesWithConjugatedRotation) {
    const tdm::frad3 in = radians_of({20.0f, 35.0f, -50.0f});
    for (const auto seq : all_sequences) {
        const auto from_quat = quat_to_mat(tdm::fquat{in, seq, signs_positive});
        const auto from_euler = tdm::euler2mat(in, seq, signs_positive);
        ASSERT_MAT_NEAR(from_quat, from_euler, 1e-5f);
    }
    const tdm::fquat q{in, tdm::rot_seq::xyz, signs_positive};
    tdm::dim_t handedness_changes = 0u;
    for (const auto& src : frames) {
        for (const auto& dst : frames) {
            SCOPED_TRACE(cell(src, dst));
            const auto c = tdm::change_of_basis<float>(src, dst);
            const auto detected = tdm::detect_rotation_sequence<float>(src, tdm::rot_seq::xyz, dst);
            const auto map = tdm::basis_map{c, tdm::rot_seq::xyz, detected, signs_positive, signs_positive};
            handedness_changes += (map.determinant == tdm::sign::negative) ? 1u : 0u;
            const auto mapped = tdm::remap_rotation(q, map);
            ASSERT_EQ(mapped.w, q.w);
            const auto conjugated = tdm::transpose(c) * quat_to_mat(q) * c;
            const auto mapped_mat = quat_to_mat(mapped);
            ASSERT_MAT_NEAR(mapped_mat, conjugated, 1e-5f);
        }
    }
    ASSERT_GT(handedness_changes, 0u);
}

TEST(TestBasisMap, QuaternionMapNeedsNoRotSign) {
    // A quaternion is the rotation itself; rot_sign only reads the Euler triple. Building the quaternion from the
    // remapped triple under the destination convention gives the remapped quaternion for every sign convention.
    const tdm::frad3 in = radians_of({20.0f, 35.0f, -50.0f});
    for (const auto& src : frames) {
        for (const auto& dst : frames) {
            for (const auto seq : all_sequences) {
                for (const auto& src_signs : all_signs) {
                    for (const auto& dst_signs : all_signs) {
                        SCOPED_TRACE(cell(src, dst, seq, src_signs, dst_signs));
                        const auto detected = tdm::detect_rotation_sequence<float>(src, seq, dst);
                        const auto map = tdm::basis_map::from<float>(src, seq, src_signs, dst, detected, dst_signs);
                        const auto mapped = tdm::remap_rotation(tdm::fquat{in, seq, src_signs}, map);
                        const tdm::fquat expected{tdm::remap_rotation(in, map), detected, dst_signs};
                        ASSERT_NEAR(mapped.x, expected.x, 1e-5f);
                        ASSERT_NEAR(mapped.y, expected.y, 1e-5f);
                        ASSERT_NEAR(mapped.z, expected.z, 1e-5f);
                        ASSERT_NEAR(mapped.w, expected.w, 1e-5f);
                    }
                }
            }
        }
    }
}

TEST(TestBasisMap, EulerMapDistributesOverWeightedDeltasAndConvertRotationDoesNot) {
    const tdm::fvec3 d1{30.0f, 40.0f, 10.0f};
    const tdm::fvec3 d2{-20.0f, 25.0f, 50.0f};
    const float w1 = 0.375f;
    const float w2 = -1.25f;
    for (const auto& src : frames) {
        for (const auto& dst : frames) {
            for (const auto seq : all_sequences) {
                for (const auto& src_signs : all_signs) {
                    SCOPED_TRACE(cell(src, dst, seq, src_signs, signs_negative));
                    const auto detected = tdm::detect_rotation_sequence<float>(src, seq, dst);
                    const auto map = tdm::basis_map::from<float>(src, seq, src_signs, dst, detected, signs_negative);
                    ASSERT_TRUE(bits_equal(tdm::remap_rotation(d1 * w1 + d2 * w2, map),
                                           tdm::remap_rotation(d1, map) * w1 + tdm::remap_rotation(d2, map) * w2));
                    ASSERT_TRUE(bits_equal(tdm::remap_rotation(d1 + d2, map),
                                           tdm::remap_rotation(d1, map) + tdm::remap_rotation(d2, map)));
                }
            }
        }
    }
    // Keeping xyz across a frame that swaps x and y re-expresses the rotation nonlinearly: the converted deltas no
    // longer sum to the converted sum.
    const auto c = tdm::change_of_basis<float>(reference_cs, frames[5]);
    const auto sum =
        tdm::convert_rotation(radians_of(d1 + d2), c, tdm::rot_seq::xyz, signs_positive, tdm::rot_seq::xyz, signs_positive);
    const auto parts =
        tdm::convert_rotation(radians_of(d1), c, tdm::rot_seq::xyz, signs_positive, tdm::rot_seq::xyz, signs_positive) +
        tdm::convert_rotation(radians_of(d2), c, tdm::rot_seq::xyz, signs_positive, tdm::rot_seq::xyz, signs_positive);
    float largest_difference = 0.0f;
    for (tdm::dim_t i = 0u; i < 3u; ++i) {
        largest_difference = std::max(largest_difference, std::fabs(sum[i].value - parts[i].value));
    }
    ASSERT_GT(largest_difference, 1e-2f);
}

TEST(TestBasisMap, QuaternionSignsAreTheDeterminantTimesTheAxisSignsUnderEverySignConvention) {
    for (const auto& src : frames) {
        for (const auto& dst : frames) {
            for (const auto seq : all_sequences) {
                const auto detected = tdm::detect_rotation_sequence<float>(src, seq, dst);
                const auto reference = tdm::basis_map::from<float>(src, seq, signs_positive, dst, detected, signs_positive);
                for (const auto& src_signs : all_signs) {
                    for (const auto& dst_signs : all_signs) {
                        SCOPED_TRACE(cell(src, dst, seq, src_signs, dst_signs));
                        const auto map = tdm::basis_map::from<float>(src, seq, src_signs, dst, detected, dst_signs);
                        for (tdm::dim_t u = 0u; u < 3u; ++u) {
                            ASSERT_EQ(map.quaternion_signs[u], map.determinant * map.axis_signs[u]);
                            ASSERT_EQ(map.quaternion_signs[u], reference.quaternion_signs[u]);
                            ASSERT_NE(map.quaternion_signs[u], tdm::sign::none);
                            // The quaternion remap negates exactly the imaginary parts whose baked sign is negative.
                            const tdm::fquat q{0.25f, -0.5f, 0.75f, 0.125f};
                            const tdm::fvec3 in{q.x, q.y, q.z};
                            const auto mapped = tdm::remap_rotation(q, map);
                            const tdm::fvec3 out{mapped.x, mapped.y, mapped.z};
                            const float expected = (map.quaternion_signs[u] == tdm::sign::negative) ? -in[u] : in[u];
                            ASSERT_TRUE(bits_equal(tdm::fvec3{out[map.target_axis[u]]}, tdm::fvec3{expected}));
                        }
                    }
                }
            }
        }
    }
}

TEST(TestBasisMap, EqualityReadsEveryMember) {
    const auto c = tdm::change_of_basis<float>(reference_cs, frames[6]);
    const auto detected = tdm::detect_rotation_sequence<float>(reference_cs, tdm::rot_seq::xyz, frames[6]);
    const auto map = tdm::basis_map{c, tdm::rot_seq::xyz, detected, signs_mixed, signs_positive};
    ASSERT_TRUE(map.valid());
    ASSERT_EQ(map, map);
    ASSERT_EQ(map, tdm::basis_map(map));
    const auto flipped = [](tdm::sign s) { return (s == tdm::sign::negative) ? tdm::sign::positive : tdm::sign::negative; };
    for (tdm::dim_t u = 0u; u < 3u; ++u) {
        auto other_axis = map;
        other_axis.target_axis[u] = (map.target_axis[u] + 1u) % 3u;
        ASSERT_NE(other_axis, map);
        auto other_axis_sign = map;
        other_axis_sign.axis_signs[u] = flipped(map.axis_signs[u]);
        ASSERT_NE(other_axis_sign, map);
        auto other_rotation_sign = map;
        other_rotation_sign.rotation_signs[u] = flipped(map.rotation_signs[u]);
        ASSERT_NE(other_rotation_sign, map);
        auto other_quaternion_sign = map;
        other_quaternion_sign.quaternion_signs[u] = flipped(map.quaternion_signs[u]);
        ASSERT_NE(other_quaternion_sign, map);
    }
    auto other_determinant = map;
    other_determinant.determinant = flipped(map.determinant);
    ASSERT_NE(other_determinant, map);
}

TEST(TestBasisMap, ValidOnlyForTheDetectedDestinationSequence) {
    const tdm::rot_seq unknown_sequences[] = {tdm::rot_seq_invalid, static_cast<tdm::rot_seq>(-1)};
    for (const auto& src : frames) {
        for (const auto& dst : frames) {
            SCOPED_TRACE(cell(src, dst));
            for (const auto seq : all_sequences) {
                SCOPED_TRACE(sequence_names[static_cast<tdm::dim_t>(seq)]);
                const auto detected = tdm::detect_rotation_sequence<float>(src, seq, dst);
                // The detected sequence builds a valid map; each of the five others names a permutation the frames
                // do not perform, so some source axis reads a zero cell of the matrix.
                for (const auto dst_seq : all_sequences) {
                    const auto map = tdm::basis_map::from<float>(src, seq, signs_positive, dst, dst_seq, signs_positive);
                    ASSERT_EQ(map.valid(), dst_seq == detected);
                    if (dst_seq != detected) {
                        bool zero_cell = false;
                        for (tdm::dim_t u = 0u; u < 3u; ++u) {
                            zero_cell = zero_cell || (map.axis_signs[u] == tdm::sign::none);
                        }
                        ASSERT_TRUE(zero_cell);
                    }
                }
                // An unknown sequence on either side leaves the target axes unset.
                for (const auto unknown : unknown_sequences) {
                    const auto unknown_dst = tdm::basis_map::from<float>(src, seq, signs_positive, dst, unknown, signs_positive);
                    const auto unknown_src = tdm::basis_map::from<float>(src, unknown, signs_positive, dst, seq, signs_positive);
                    ASSERT_FALSE(unknown_dst.valid());
                    ASSERT_FALSE(unknown_src.valid());
                    for (tdm::dim_t u = 0u; u < 3u; ++u) {
                        ASSERT_EQ(unknown_dst.target_axis[u], 0u);
                        ASSERT_EQ(unknown_src.target_axis[u], 0u);
                        ASSERT_EQ(unknown_dst.axis_signs[u], tdm::sign::none);
                        ASSERT_EQ(unknown_src.axis_signs[u], tdm::sign::none);
                    }
                }
            }
        }
    }
}

TEST(TestBasisMap, AMatrixThatIsNoPermutationIsNotValid) {
    // Two rows select the same column: the second row reads a zero cell on the axis the sequences name for it.
    const tdm::fmat3 repeated_axis{1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    const auto from_matrix = tdm::basis_map{repeated_axis, tdm::rot_seq::xyz, tdm::rot_seq::xyz, signs_positive, signs_positive};
    ASSERT_EQ(from_matrix.axis_signs[1], tdm::sign::none);
    ASSERT_FALSE(from_matrix.valid());
    // The change of basis from an invalid frame is such a matrix.
    constexpr tdm::coord_sys degenerate_cs{tdm::axis_dir::right, tdm::axis_dir::left, tdm::axis_dir::up};
    ASSERT_FALSE(degenerate_cs.valid<float>());
    for (const auto dst_seq : all_sequences) {
        SCOPED_TRACE(sequence_names[static_cast<tdm::dim_t>(dst_seq)]);
        const auto from_frame =
            tdm::basis_map::from<float>(degenerate_cs, tdm::rot_seq::xyz, signs_positive, reference_cs, dst_seq, signs_positive);
        ASSERT_EQ(from_frame.determinant, tdm::sign::none);
        ASSERT_FALSE(from_frame.valid());
    }
    // An unrecognized axis is a zero row of the basis: identical frames carrying it give a zero sign on that axis and
    // a zero determinant.
    constexpr tdm::coord_sys unknown_axis_cs{static_cast<tdm::axis_dir>(99), tdm::axis_dir::up, tdm::axis_dir::front};
    const auto from_zero_row = tdm::basis_map::from<float>(unknown_axis_cs,
                                                           tdm::rot_seq::xyz,
                                                           signs_positive,
                                                           unknown_axis_cs,
                                                           tdm::rot_seq::xyz,
                                                           signs_positive);
    ASSERT_EQ(from_zero_row.axis_signs[0], tdm::sign::none);
    ASSERT_EQ(from_zero_row.determinant, tdm::sign::none);
    ASSERT_FALSE(from_zero_row.valid());
    // A map nobody built has every target axis at 0 and is not valid either.
    ASSERT_FALSE(tdm::basis_map{}.valid());
}
