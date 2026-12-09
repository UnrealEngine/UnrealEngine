// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "trimd/Macros.h"
#include "trimd/Platform.h"
#include "trimd/Utils.h"

TRIMD_IGNORE_STDLIB_WARNINGS_PUSH
#include <cstddef>
#include <type_traits>
#include <utility>
TRIMD_IGNORE_STDLIB_WARNINGS_POP

namespace trimd {

namespace fallback {

template<typename T128>
struct T256 {
    using value_type = typename T128::value_type;
    using meta = typename T128::meta;

    T128 data1;
    T128 data2;

    FORCE_INLINE T256(const T128& d1, const T128& d2) :
        data1{d1},
        data2{d2} {
    }

    FORCE_INLINE T256() :
        data1{},
        data2{} {
    }

    FORCE_INLINE
    T256(value_type v1, value_type v2, value_type v3, value_type v4, value_type v5, value_type v6, value_type v7, value_type v8) :
        data1{v1, v2, v3, v4},
        data2{v5, v6, v7, v8} {
    }

    // Four values where the halves have two lanes (the double vectors').
    template<std::size_t N = T128::size(), typename = typename std::enable_if<N == 2>::type>
    FORCE_INLINE T256(value_type v1, value_type v2, value_type v3, value_type v4) :
        data1{v1, v2},
        data2{v3, v4} {
    }

    explicit FORCE_INLINE T256(value_type value) :
        data1{value},
        data2{value} {
    }

    template<typename U>
    static FORCE_INLINE T256 fromAlignedSource(const U* source) {
        return T256{T128::fromAlignedSource(source), T128::fromAlignedSource(source + T128::size())};
    }

    template<typename U>
    static FORCE_INLINE T256 fromUnalignedSource(const U* source) {
        return T256{T128::fromUnalignedSource(source), T128::fromUnalignedSource(source + T128::size())};
    }

    template<typename U>
    static FORCE_INLINE T256 loadSingleValue(const U* source) {
        return T256{T128::loadSingleValue(source), T128{}};
    }

    template<typename U>
    static FORCE_INLINE void prefetchT0(const U* source) {
        T128::prefetchT0(source);
    }

    template<typename U>
    static FORCE_INLINE void prefetchT1(const U* source) {
        T128::prefetchT1(source);
    }

    template<typename U>
    static FORCE_INLINE void prefetchT2(const U* source) {
        T128::prefetchT2(source);
    }

    template<typename U>
    static FORCE_INLINE void prefetchNTA(const U* source) {
        T128::prefetchNTA(source);
    }

    template<typename U>
    FORCE_INLINE void alignedLoad(const U* source) {
        data1.alignedLoad(source);
        data2.alignedLoad(source + T128::size());
    }

    template<typename U>
    FORCE_INLINE void unalignedLoad(const U* source) {
        data1.unalignedLoad(source);
        data2.unalignedLoad(source + T128::size());
    }

    template<typename U>
    FORCE_INLINE void alignedStore(U* dest) const {
        data1.alignedStore(dest);
        data2.alignedStore(dest + T128::size());
    }

    template<typename U>
    FORCE_INLINE void unalignedStore(U* dest) const {
        data1.unalignedStore(dest);
        data2.unalignedStore(dest + T128::size());
    }

    template<typename U>
    FORCE_INLINE void alignedStore(U* dest, const Mask<2u * T128::size(), meta>& mask) const {
        data1.alignedStore(dest, Mask<T128::size(), meta>{mask.data});
        data2.alignedStore(dest + T128::size(), Mask<T128::size(), meta>{mask.data >> T128::size()});
    }

    template<typename U>
    FORCE_INLINE void unalignedStore(U* dest, const Mask<2u * T128::size(), meta>& mask) const {
        data1.unalignedStore(dest, Mask<T128::size(), meta>{mask.data});
        data2.unalignedStore(dest + T128::size(), Mask<T128::size(), meta>{mask.data >> T128::size()});
    }

    // The halves' sums added, an integer element's with the wrap-around of the halves' own.
    template<typename U = value_type>
    FORCE_INLINE typename std::enable_if<std::is_floating_point<U>::value, value_type>::type sum() const {
        return data1.sum() + data2.sum();
    }

    template<typename U = value_type>
    FORCE_INLINE typename std::enable_if<std::is_integral<U>::value, value_type>::type sum() const {
        return impl::add(data1.sum(), data2.sum());
    }

    FORCE_INLINE T256& operator+=(const T256& rhs) {
        data1 += rhs.data1;
        data2 += rhs.data2;
        return *this;
    }

    FORCE_INLINE T256& operator-=(const T256& rhs) {
        data1 -= rhs.data1;
        data2 -= rhs.data2;
        return *this;
    }

    FORCE_INLINE T256& operator*=(const T256& rhs) {
        data1 *= rhs.data1;
        data2 *= rhs.data2;
        return *this;
    }

    FORCE_INLINE T256& operator/=(const T256& rhs) {
        data1 /= rhs.data1;
        data2 /= rhs.data2;
        return *this;
    }

    FORCE_INLINE T256& operator&=(const T256& rhs) {
        data1 &= rhs.data1;
        data2 &= rhs.data2;
        return *this;
    }

    FORCE_INLINE T256& operator|=(const T256& rhs) {
        data1 |= rhs.data1;
        data2 |= rhs.data2;
        return *this;
    }

    FORCE_INLINE T256& operator^=(const T256& rhs) {
        data1 ^= rhs.data1;
        data2 ^= rhs.data2;
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return T128::size() * 2ul;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        // T128 alignment is the minimal requirement, but it might be beneficial to force here an alignment
        // of a theoretical T256, so the autovectorizer might generate better code on platforms not directly
        // supported by TRiMD.
        return T128::alignment();
    }

    static constexpr FORCE_INLINE FPModel model() {
        return T128::model();
    }
};

template<typename T128>
FORCE_INLINE T256<T128> operator==(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>{lhs.data1 == rhs.data1, lhs.data2 == rhs.data2};
}

template<typename T128>
FORCE_INLINE T256<T128> operator!=(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>{lhs.data1 != rhs.data1, lhs.data2 != rhs.data2};
}

template<typename T128>
FORCE_INLINE T256<T128> operator<(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>{lhs.data1 < rhs.data1, lhs.data2 < rhs.data2};
}

template<typename T128>
FORCE_INLINE T256<T128> operator<=(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>{lhs.data1 <= rhs.data1, lhs.data2 <= rhs.data2};
}

template<typename T128>
FORCE_INLINE T256<T128> operator>(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>{lhs.data1 > rhs.data1, lhs.data2 > rhs.data2};
}

template<typename T128>
FORCE_INLINE T256<T128> operator>=(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>{lhs.data1 >= rhs.data1, lhs.data2 >= rhs.data2};
}

template<typename T128>
FORCE_INLINE T256<T128> operator+(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>(lhs) += rhs;
}

template<typename T128>
FORCE_INLINE T256<T128> operator-(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>(lhs) -= rhs;
}

template<typename T128>
FORCE_INLINE T256<T128> operator*(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>(lhs) *= rhs;
}

template<typename T128>
FORCE_INLINE T256<T128> operator/(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>(lhs) /= rhs;
}

template<typename T128>
FORCE_INLINE T256<T128> operator&(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>(lhs) &= rhs;
}

template<typename T128>
FORCE_INLINE T256<T128> operator|(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>(lhs) |= rhs;
}

template<typename T128>
FORCE_INLINE T256<T128> operator^(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>(lhs) ^= rhs;
}

template<typename T128>
FORCE_INLINE T256<T128> operator~(const T256<T128>& rhs) {
    return T256<T128>{~rhs.data1, ~rhs.data2};
}

template<typename T128>
FORCE_INLINE void transpose(T256<T128>& row0,
                            T256<T128>& row1,
                            T256<T128>& row2,
                            T256<T128>& row3,
                            T256<T128>& row4,
                            T256<T128>& row5,
                            T256<T128>& row6,
                            T256<T128>& row7) {
    transpose(row0.data1, row1.data1, row2.data1, row3.data1);
    transpose(row0.data2, row1.data2, row2.data2, row3.data2);
    transpose(row4.data1, row5.data1, row6.data1, row7.data1);
    transpose(row4.data2, row5.data2, row6.data2, row7.data2);
    std::swap(row0.data2, row4.data1);
    std::swap(row1.data2, row5.data1);
    std::swap(row2.data2, row6.data1);
    std::swap(row3.data2, row7.data1);
}

// Forwards FMA to each half via ADL on T128 - the implementation in avx/sse/
// neon/scalar fires. If the underlying T128 has hardware FMA the result is a
// single rounded op per lane; otherwise it falls back to mul+add per half.
template<typename T128>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T128::value_type>::value, T256<T128>>::type
fma(const T256<T128>& a, const T256<T128>& b, const T256<T128>& c) {
    return T256<T128>{fma(a.data1, b.data1, c.data1), fma(a.data2, b.data2, c.data2)};
}

template<typename T128>
FORCE_INLINE T256<T128> abs(const T256<T128>& rhs) {
    return T256<T128>{abs(rhs.data1), abs(rhs.data2)};
}

template<typename T128>
FORCE_INLINE T256<T128> andnot(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>{andnot(lhs.data1, rhs.data1), andnot(lhs.data2, rhs.data2)};
}

template<typename T128>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T128::value_type>::value, T256<T128>>::type
rsqrt(const T256<T128>& rhs) {
    return T256<T128>{rsqrt(rhs.data1), rsqrt(rhs.data2)};
}

template<typename T128>
FORCE_INLINE T256<T128> select(const T256<T128>& condition, const T256<T128>& a, const T256<T128>& b) {
    return T256<T128>{select(condition.data1, a.data1, b.data1), select(condition.data2, a.data2, b.data2)};
}

template<typename T128>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T128::value_type>::value, T256<T128>>::type
copysign(const T256<T128>& magnitude, const T256<T128>& sign) {
    return T256<T128>{copysign(magnitude.data1, sign.data1), copysign(magnitude.data2, sign.data2)};
}

template<typename T128>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T128::value_type>::value, T256<T128>>::type
sqrt(const T256<T128>& v) {
    return T256<T128>{sqrt(v.data1), sqrt(v.data2)};
}

template<typename T128>
FORCE_INLINE T256<T128> operator-(const T256<T128>& v) {
    return T256<T128>{-v.data1, -v.data2};
}

template<typename T128>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T128::value_type>::value, T256<T128>>::type
sin(const T256<T128>& v) {
    return T256<T128>{sin(v.data1), sin(v.data2)};
}

template<typename T128>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T128::value_type>::value, T256<T128>>::type
cos(const T256<T128>& v) {
    return T256<T128>{cos(v.data1), cos(v.data2)};
}

template<typename T128>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T128::value_type>::value, T256<T128>>::type
asin(const T256<T128>& v) {
    return T256<T128>{asin(v.data1), asin(v.data2)};
}

template<typename T128>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T128::value_type>::value, T256<T128>>::type
acos(const T256<T128>& v) {
    return T256<T128>{acos(v.data1), acos(v.data2)};
}

template<typename T128>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T128::value_type>::value, T256<T128>>::type
atan2(const T256<T128>& y, const T256<T128>& x) {
    return T256<T128>{atan2(y.data1, x.data1), atan2(y.data2, x.data2)};
}

template<typename T128>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T128::value_type>::value, T256<T128>>::type
rcp(const T256<T128>& rhs) {
    return T256<T128>{rcp(rhs.data1), rcp(rhs.data2)};
}

template<typename T128>
FORCE_INLINE T256<T128>(min)(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>{min TRIMD_PREVENT_MACRO_SUBSTITUTION(lhs.data1, rhs.data1),
                      min TRIMD_PREVENT_MACRO_SUBSTITUTION(lhs.data2, rhs.data2)};
}

template<typename T128>
FORCE_INLINE T256<T128>(max)(const T256<T128>& lhs, const T256<T128>& rhs) {
    return T256<T128>{max TRIMD_PREVENT_MACRO_SUBSTITUTION(lhs.data1, rhs.data1),
                      max TRIMD_PREVENT_MACRO_SUBSTITUTION(lhs.data2, rhs.data2)};
}

// bitcast (Utils.h) half by half: the halves' module overload where it has one, Utils.h's form otherwise.
template<typename TTarget, typename T128, typename THalf = decltype(TTarget::data1)>
FORCE_INLINE typename std::enable_if<std::is_same<TTarget, T256<THalf>>::value, TTarget>::type bitcast(const T256<T128>& source) {
    using trimd::bitcast;
    return TTarget{bitcast<THalf>(source.data1), bitcast<THalf>(source.data2)};
}

// T512 mirrors T256 but doubles up two T256 halves. Used as the fallback for
// `trimd::F512` when no native AVX-512 type is available - the same trick we
// use to derive T256 from a pair of T128s.
template<typename T256Type>
struct T512 {
    using value_type = typename T256Type::value_type;
    using meta = typename T256Type::meta;

    T256Type data1;
    T256Type data2;

    FORCE_INLINE T512(const T256Type& d1, const T256Type& d2) :
        data1{d1},
        data2{d2} {
    }

    FORCE_INLINE T512() :
        data1{},
        data2{} {
    }

    FORCE_INLINE T512(value_type v1,
                      value_type v2,
                      value_type v3,
                      value_type v4,
                      value_type v5,
                      value_type v6,
                      value_type v7,
                      value_type v8,
                      value_type v9,
                      value_type v10,
                      value_type v11,
                      value_type v12,
                      value_type v13,
                      value_type v14,
                      value_type v15,
                      value_type v16) :
        data1{v1, v2, v3, v4, v5, v6, v7, v8},
        data2{v9, v10, v11, v12, v13, v14, v15, v16} {
    }

    // Eight values where the halves have four lanes (the double vectors').
    template<std::size_t N = T256Type::size(), typename = typename std::enable_if<N == 4>::type>
    FORCE_INLINE
    T512(value_type v1, value_type v2, value_type v3, value_type v4, value_type v5, value_type v6, value_type v7, value_type v8) :
        data1{v1, v2, v3, v4},
        data2{v5, v6, v7, v8} {
    }

    FORCE_INLINE explicit T512(value_type value) :
        data1{value},
        data2{value} {
    }

    template<typename U>
    static FORCE_INLINE T512 fromAlignedSource(const U* source) {
        return T512{T256Type::fromAlignedSource(source), T256Type::fromAlignedSource(source + T256Type::size())};
    }

    template<typename U>
    static FORCE_INLINE T512 fromUnalignedSource(const U* source) {
        return T512{T256Type::fromUnalignedSource(source), T256Type::fromUnalignedSource(source + T256Type::size())};
    }

    template<typename U>
    static FORCE_INLINE T512 loadSingleValue(const U* source) {
        return T512{T256Type::loadSingleValue(source), T256Type{}};
    }

    template<typename U>
    static FORCE_INLINE void prefetchT0(const U* source) {
        T256Type::prefetchT0(source);
    }

    template<typename U>
    static FORCE_INLINE void prefetchT1(const U* source) {
        T256Type::prefetchT1(source);
    }

    template<typename U>
    static FORCE_INLINE void prefetchT2(const U* source) {
        T256Type::prefetchT2(source);
    }

    template<typename U>
    static FORCE_INLINE void prefetchNTA(const U* source) {
        T256Type::prefetchNTA(source);
    }

    template<typename U>
    FORCE_INLINE void alignedLoad(const U* source) {
        data1.alignedLoad(source);
        data2.alignedLoad(source + T256Type::size());
    }

    template<typename U>
    FORCE_INLINE void unalignedLoad(const U* source) {
        data1.unalignedLoad(source);
        data2.unalignedLoad(source + T256Type::size());
    }

    template<typename U>
    FORCE_INLINE void alignedStore(U* dest) const {
        data1.alignedStore(dest);
        data2.alignedStore(dest + T256Type::size());
    }

    template<typename U>
    FORCE_INLINE void unalignedStore(U* dest) const {
        data1.unalignedStore(dest);
        data2.unalignedStore(dest + T256Type::size());
    }

    template<typename U>
    FORCE_INLINE void alignedStore(U* dest, const Mask<2u * T256Type::size(), meta>& mask) const {
        data1.alignedStore(dest, Mask<T256Type::size(), meta>{mask.data});
        data2.alignedStore(dest + T256Type::size(), Mask<T256Type::size(), meta>{mask.data >> T256Type::size()});
    }

    template<typename U>
    FORCE_INLINE void unalignedStore(U* dest, const Mask<2u * T256Type::size(), meta>& mask) const {
        data1.unalignedStore(dest, Mask<T256Type::size(), meta>{mask.data});
        data2.unalignedStore(dest + T256Type::size(), Mask<T256Type::size(), meta>{mask.data >> T256Type::size()});
    }

    template<typename U = value_type>
    FORCE_INLINE typename std::enable_if<std::is_floating_point<U>::value, value_type>::type sum() const {
        return data1.sum() + data2.sum();
    }

    template<typename U = value_type>
    FORCE_INLINE typename std::enable_if<std::is_integral<U>::value, value_type>::type sum() const {
        return impl::add(data1.sum(), data2.sum());
    }

    FORCE_INLINE T512& operator+=(const T512& rhs) {
        data1 += rhs.data1;
        data2 += rhs.data2;
        return *this;
    }

    FORCE_INLINE T512& operator-=(const T512& rhs) {
        data1 -= rhs.data1;
        data2 -= rhs.data2;
        return *this;
    }

    FORCE_INLINE T512& operator*=(const T512& rhs) {
        data1 *= rhs.data1;
        data2 *= rhs.data2;
        return *this;
    }

    FORCE_INLINE T512& operator/=(const T512& rhs) {
        data1 /= rhs.data1;
        data2 /= rhs.data2;
        return *this;
    }

    FORCE_INLINE T512& operator&=(const T512& rhs) {
        data1 &= rhs.data1;
        data2 &= rhs.data2;
        return *this;
    }

    FORCE_INLINE T512& operator|=(const T512& rhs) {
        data1 |= rhs.data1;
        data2 |= rhs.data2;
        return *this;
    }

    FORCE_INLINE T512& operator^=(const T512& rhs) {
        data1 ^= rhs.data1;
        data2 ^= rhs.data2;
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return T256Type::size() * 2ul;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return T256Type::alignment();
    }

    static constexpr FORCE_INLINE FPModel model() {
        return T256Type::model();
    }
};

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator==(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>{lhs.data1 == rhs.data1, lhs.data2 == rhs.data2};
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator!=(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>{lhs.data1 != rhs.data1, lhs.data2 != rhs.data2};
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator<(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>{lhs.data1 < rhs.data1, lhs.data2 < rhs.data2};
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator<=(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>{lhs.data1 <= rhs.data1, lhs.data2 <= rhs.data2};
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator>(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>{lhs.data1 > rhs.data1, lhs.data2 > rhs.data2};
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator>=(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>{lhs.data1 >= rhs.data1, lhs.data2 >= rhs.data2};
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator+(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>(lhs) += rhs;
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator-(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>(lhs) -= rhs;
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator*(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>(lhs) *= rhs;
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator/(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>(lhs) /= rhs;
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator&(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>(lhs) &= rhs;
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator|(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>(lhs) |= rhs;
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator^(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>(lhs) ^= rhs;
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator~(const T512<T256Type>& rhs) {
    return T512<T256Type>{~rhs.data1, ~rhs.data2};
}

template<typename T256Type>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T256Type::value_type>::value, T512<T256Type>>::type
fma(const T512<T256Type>& a, const T512<T256Type>& b, const T512<T256Type>& c) {
    return T512<T256Type>{fma(a.data1, b.data1, c.data1), fma(a.data2, b.data2, c.data2)};
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> abs(const T512<T256Type>& rhs) {
    return T512<T256Type>{abs(rhs.data1), abs(rhs.data2)};
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> andnot(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>{andnot(lhs.data1, rhs.data1), andnot(lhs.data2, rhs.data2)};
}

template<typename T256Type>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T256Type::value_type>::value, T512<T256Type>>::type
rsqrt(const T512<T256Type>& rhs) {
    return T512<T256Type>{rsqrt(rhs.data1), rsqrt(rhs.data2)};
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> select(const T512<T256Type>& condition, const T512<T256Type>& a, const T512<T256Type>& b) {
    return T512<T256Type>{select(condition.data1, a.data1, b.data1), select(condition.data2, a.data2, b.data2)};
}

template<typename T256Type>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T256Type::value_type>::value, T512<T256Type>>::type
copysign(const T512<T256Type>& magnitude, const T512<T256Type>& sign) {
    return T512<T256Type>{copysign(magnitude.data1, sign.data1), copysign(magnitude.data2, sign.data2)};
}

template<typename T256Type>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T256Type::value_type>::value, T512<T256Type>>::type
sqrt(const T512<T256Type>& v) {
    return T512<T256Type>{sqrt(v.data1), sqrt(v.data2)};
}

template<typename T256Type>
FORCE_INLINE T512<T256Type> operator-(const T512<T256Type>& v) {
    return T512<T256Type>{-v.data1, -v.data2};
}

template<typename T256Type>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T256Type::value_type>::value, T512<T256Type>>::type
sin(const T512<T256Type>& v) {
    return T512<T256Type>{sin(v.data1), sin(v.data2)};
}

template<typename T256Type>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T256Type::value_type>::value, T512<T256Type>>::type
cos(const T512<T256Type>& v) {
    return T512<T256Type>{cos(v.data1), cos(v.data2)};
}

template<typename T256Type>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T256Type::value_type>::value, T512<T256Type>>::type
asin(const T512<T256Type>& v) {
    return T512<T256Type>{asin(v.data1), asin(v.data2)};
}

template<typename T256Type>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T256Type::value_type>::value, T512<T256Type>>::type
acos(const T512<T256Type>& v) {
    return T512<T256Type>{acos(v.data1), acos(v.data2)};
}

template<typename T256Type>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T256Type::value_type>::value, T512<T256Type>>::type
atan2(const T512<T256Type>& y, const T512<T256Type>& x) {
    return T512<T256Type>{atan2(y.data1, x.data1), atan2(y.data2, x.data2)};
}

template<typename T256Type>
FORCE_INLINE typename std::enable_if<std::is_floating_point<typename T256Type::value_type>::value, T512<T256Type>>::type
rcp(const T512<T256Type>& rhs) {
    return T512<T256Type>{rcp(rhs.data1), rcp(rhs.data2)};
}

template<typename T256Type>
FORCE_INLINE T512<T256Type>(min)(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>{min TRIMD_PREVENT_MACRO_SUBSTITUTION(lhs.data1, rhs.data1),
                          min TRIMD_PREVENT_MACRO_SUBSTITUTION(lhs.data2, rhs.data2)};
}

template<typename T256Type>
FORCE_INLINE T512<T256Type>(max)(const T512<T256Type>& lhs, const T512<T256Type>& rhs) {
    return T512<T256Type>{max TRIMD_PREVENT_MACRO_SUBSTITUTION(lhs.data1, rhs.data1),
                          max TRIMD_PREVENT_MACRO_SUBSTITUTION(lhs.data2, rhs.data2)};
}

template<typename TTarget, typename T256Type, typename THalf = decltype(TTarget::data1)>
FORCE_INLINE typename std::enable_if<std::is_same<TTarget, T512<THalf>>::value, TTarget>::type
bitcast(const T512<T256Type>& source) {
    using trimd::bitcast;
    return TTarget{bitcast<THalf>(source.data1), bitcast<THalf>(source.data2)};
}

}  // namespace fallback

namespace impl {

template<typename T128>
struct LaneOf<fallback::T256<T128>> : LaneOf<T128> {};

template<typename T256>
struct LaneOf<fallback::T512<T256>> : LaneOf<T256> {};

// A composite converts half by half.
template<typename TTarget128, typename TSource128>
struct Convert<fallback::T256<TTarget128>, fallback::T256<TSource128>> {
    static FORCE_INLINE fallback::T256<TTarget128> convert(const fallback::T256<TSource128>& source) {
        return fallback::T256<TTarget128>{Convert<TTarget128, TSource128>::convert(source.data1),
                                          Convert<TTarget128, TSource128>::convert(source.data2)};
    }
};

template<typename TTarget256, typename TSource256>
struct Convert<fallback::T512<TTarget256>, fallback::T512<TSource256>> {
    static FORCE_INLINE fallback::T512<TTarget256> convert(const fallback::T512<TSource256>& source) {
        return fallback::T512<TTarget256>{Convert<TTarget256, TSource256>::convert(source.data1),
                                          Convert<TTarget256, TSource256>::convert(source.data2)};
    }
};

// The first half's lanes are the Mask's low bits.
template<std::size_t N, typename Meta, typename T128>
struct Convert<Mask<N, Meta>, fallback::T256<T128>> {
    static_assert(N == 2u * T128::size(), "The Mask has the composite's lane count.");
    static_assert(std::is_same<Meta, typename T128::meta>::value, "The Mask carries the composite's Meta.");

    static FORCE_INLINE Mask<N, Meta> convert(const fallback::T256<T128>& source) {
        return Mask<N, Meta>{Convert<Mask<N / 2u, Meta>, T128>::convert(source.data1).data |
                             (Convert<Mask<N / 2u, Meta>, T128>::convert(source.data2).data << (N / 2u))};
    }
};

template<typename T128, std::size_t N, typename Meta>
struct Convert<fallback::T256<T128>, Mask<N, Meta>> {
    static_assert(N == 2u * T128::size(), "The Mask has the composite's lane count.");
    static_assert(std::is_same<Meta, typename T128::meta>::value, "The Mask carries the composite's Meta.");

    static FORCE_INLINE fallback::T256<T128> convert(const Mask<N, Meta>& source) {
        return fallback::T256<T128>{Convert<T128, Mask<N / 2u, Meta>>::convert(Mask<N / 2u, Meta>{source.data}),
                                    Convert<T128, Mask<N / 2u, Meta>>::convert(Mask<N / 2u, Meta>{source.data >> (N / 2u)})};
    }
};

template<std::size_t N, typename Meta, typename T256Type>
struct Convert<Mask<N, Meta>, fallback::T512<T256Type>> {
    static_assert(N == 2u * T256Type::size(), "The Mask has the composite's lane count.");
    static_assert(std::is_same<Meta, typename T256Type::meta>::value, "The Mask carries the composite's Meta.");

    static FORCE_INLINE Mask<N, Meta> convert(const fallback::T512<T256Type>& source) {
        return Mask<N, Meta>{Convert<Mask<N / 2u, Meta>, T256Type>::convert(source.data1).data |
                             (Convert<Mask<N / 2u, Meta>, T256Type>::convert(source.data2).data << (N / 2u))};
    }
};

template<typename T256Type, std::size_t N, typename Meta>
struct Convert<fallback::T512<T256Type>, Mask<N, Meta>> {
    static_assert(N == 2u * T256Type::size(), "The Mask has the composite's lane count.");
    static_assert(std::is_same<Meta, typename T256Type::meta>::value, "The Mask carries the composite's Meta.");

    static FORCE_INLINE fallback::T512<T256Type> convert(const Mask<N, Meta>& source) {
        return fallback::T512<T256Type>{
            Convert<T256Type, Mask<N / 2u, Meta>>::convert(Mask<N / 2u, Meta>{source.data}),
            Convert<T256Type, Mask<N / 2u, Meta>>::convert(Mask<N / 2u, Meta>{source.data >> (N / 2u)})};
    }
};

}  // namespace impl

}  // namespace trimd
