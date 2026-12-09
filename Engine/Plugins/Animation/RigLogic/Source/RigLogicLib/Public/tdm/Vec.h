// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "tdm/Arithmetic.h"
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

// The two arms of vec::normalize, one per scale_policy.
template<scale_policy P, dim_t L, typename T>
TDM_FORCE_INLINE typename std::enable_if<P == scale_policy::normal, vec<L, T>>::type normalize(const vec<L, T>& v) {
    vec<L, T> unit{v};
    const T l = unit.length();
    for (dim_t i = {}; i < L; ++i) {
        unit[i] /= l;
    }
    return unit;
}

// The largest-component arm: the vector divided by its largest component magnitude, then by its length, which is
// then of unit order. The divisor and its reciprocal are both kept normal, for a division that forms the reciprocal:
// a subnormal largest magnitude is lifted by 1 / epsilon, a power of two that lands the smallest subnormal on the
// smallest normal value, and one whose reciprocal would be subnormal is dropped by epsilon; a power of two scales the
// divisor exactly, and every dividend whose quotient does not underflow anyway.
template<scale_policy P, dim_t L, typename T>
TDM_FORCE_INLINE typename std::enable_if<P == scale_policy::any, vec<L, T>>::type normalize(const vec<L, T>& v) {
    using E = typename element<T>::type;
    const T one{static_cast<E>(1)};
    const T smallest{std::numeric_limits<E>::min()};
    const T epsilon{std::numeric_limits<E>::epsilon()};
    T largest = {};
    for (dim_t i = {}; i < L; ++i) {
        const T magnitude = impl::abs(v[i]);
        largest = impl::select(magnitude > largest, magnitude, largest);
    }
    const T lift = impl::select(largest < smallest, one / epsilon, impl::select(largest > one / smallest, epsilon, one));
    const T divisor = largest * lift;
    vec<L, T> scaled{v};
    for (dim_t i = {}; i < L; ++i) {
        scaled[i] = (scaled[i] * lift) / divisor;
    }
    const T l = impl::sqrt((scaled * scaled).sum());
    vec<L, T> rescued{scaled};
    for (dim_t i = {}; i < L; ++i) {
        rescued[i] /= l;
    }
    const T l2 = (v * v).sum();
    const auto above = l2 >= smallest;
    const auto below = l2 <= T{std::numeric_limits<E>::max()};
    vec<L, T> unit = impl::normalize<scale_policy::normal>(v);
    for (dim_t i = {}; i < L; ++i) {
        unit[i] = impl::select(above, impl::select(below, unit[i], rescued[i]), rescued[i]);
    }
    return unit;
}

}  // namespace impl

template<dim_t L, typename T>
struct vec {
    using value_type = T;

    TDM_FORCE_INLINE static constexpr dim_t dimensions() {
        return L;
    }

    value_type values[L];

    TDM_FORCE_INLINE vec() :
        values{} {
    }

    ~vec() = default;

    TDM_FORCE_INLINE vec(const vec& rhs) = default;
    TDM_FORCE_INLINE vec& operator=(const vec& rhs) = default;

    TDM_FORCE_INLINE vec(vec&& rhs) = default;
    TDM_FORCE_INLINE vec& operator=(vec&& rhs) = default;

    // Another element's vector converts component by component through an explicit cast: a narrowing one (double to
    // float) is spelled, not left to an algorithm's implicit conversion.
    template<typename U>
    TDM_FORCE_INLINE vec(const vec<L, U>& rhs) {
        for (dim_t i = {}; i < L; ++i) {
            values[i] = static_cast<T>(rhs.values[i]);
        }
    }

    template<typename U>
    TDM_FORCE_INLINE vec& operator=(const vec<L, U>& rhs) {
        for (dim_t i = {}; i < L; ++i) {
            values[i] = static_cast<T>(rhs.values[i]);
        }
        return *this;
    }

    template<typename... Vs, typename std::enable_if<(sizeof...(Vs) == L) || (sizeof...(Vs) == 0)>::type* = nullptr>
    TDM_FORCE_INLINE vec(Vs... vs) :
        values{vs...} {
    }

    template<typename U, typename..., typename std::enable_if<std::is_convertible<U, T>::value && (L > 1)>::type* = nullptr>
    TDM_FORCE_INLINE explicit vec(U v) {
        std::fill_n(values, dimensions(), v);
    }

    template<typename U, typename..., typename std::enable_if<std::is_convertible<U, T>::value>::type* = nullptr>
    TDM_FORCE_INLINE explicit vec(U* pv) {
        for (dim_t i = {}; i < L; ++i) {
            values[i] = static_cast<T>(pv[i]);
        }
    }

    TDM_FORCE_INLINE T& operator[](dim_t index) {
        assert(index < dimensions());
        return values[index];
    }

    TDM_FORCE_INLINE const T& operator[](dim_t index) const {
        assert(index < dimensions());
        return values[index];
    }

    TDM_FORCE_INLINE vec& operator++() {
        for (dim_t i = {}; i < L; ++i) {
            ++values[i];
        }
        return *this;
    }

    TDM_FORCE_INLINE vec& operator--() {
        for (dim_t i = {}; i < L; ++i) {
            --values[i];
        }
        return *this;
    }

    // The scalar or element operand by value: `v *= v[i]` then reads one copy, not the component the loop rewrites.
    template<typename U>
    TDM_FORCE_INLINE vec& operator+=(U rhs) {
        for (dim_t i = {}; i < L; ++i) {
            values[i] += rhs;
        }
        return *this;
    }

    template<typename U>
    TDM_FORCE_INLINE vec& operator+=(const vec<L, U>& rhs) {
        for (dim_t i = {}; i < L; ++i) {
            values[i] += rhs.values[i];
        }
        return *this;
    }

    TDM_FORCE_INLINE vec& operator+=(const vec& rhs) {
        return operator+= <T>(rhs);
    }

    template<typename U>
    TDM_FORCE_INLINE vec& operator-=(U rhs) {
        for (dim_t i = {}; i < L; ++i) {
            values[i] -= rhs;
        }
        return *this;
    }

    template<typename U>
    TDM_FORCE_INLINE vec& operator-=(const vec<L, U>& rhs) {
        for (dim_t i = {}; i < L; ++i) {
            values[i] -= rhs.values[i];
        }
        return *this;
    }

    TDM_FORCE_INLINE vec& operator-=(const vec& rhs) {
        return operator-= <T>(rhs);
    }

    template<typename U>
    TDM_FORCE_INLINE vec& operator*=(U rhs) {
        for (dim_t i = {}; i < L; ++i) {
            values[i] *= rhs;
        }
        return *this;
    }

    template<typename U>
    TDM_FORCE_INLINE vec& operator*=(const vec<L, U>& rhs) {
        for (dim_t i = {}; i < L; ++i) {
            values[i] *= rhs.values[i];
        }
        return *this;
    }

    TDM_FORCE_INLINE vec& operator*=(const vec& rhs) {
        return operator*= <T>(rhs);
    }

    template<typename U>
    TDM_FORCE_INLINE vec& operator/=(U rhs) {
        for (dim_t i = {}; i < L; ++i) {
            values[i] /= rhs;
        }
        return *this;
    }

    template<typename U>
    TDM_FORCE_INLINE vec& operator/=(const vec<L, U>& rhs) {
        for (dim_t i = {}; i < L; ++i) {
            values[i] /= rhs.values[i];
        }
        return *this;
    }

    TDM_FORCE_INLINE vec& operator/=(const vec& rhs) {
        return operator/= <T>(rhs);
    }

    template<typename..., typename V = T>
    TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<V>::value, V>::type length() const {
        const auto& v = *this;
        return impl::sqrt((v * v).sum());
    }

    template<scale_policy P = scale_policy::normal, typename..., typename V = T>
    TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<V>::value, vec&>::type normalize() {
        return *this = impl::normalize<P>(*this);
    }

    TDM_FORCE_INLINE vec& negate() {
        for (dim_t i = {}; i < L; ++i) {
            values[i] = -values[i];
        }
        return *this;
    }

    TDM_FORCE_INLINE T sum() const {
        T retval = {};
        for (dim_t i = {}; i < L; ++i) {
            retval += values[i];
        }
        return retval;
    }
};

template<dim_t L, typename T>
TDM_FORCE_INLINE bool operator==(const vec<L, T>& lhs, const vec<L, T>& rhs) {
    bool equal = true;
    for (dim_t i = {}; i < L; ++i) {
        equal = equal && (lhs[i] == rhs[i]);
    }
    return equal;
}

template<dim_t L, typename T>
TDM_FORCE_INLINE bool operator!=(const vec<L, T>& lhs, const vec<L, T>& rhs) {
    return !(lhs == rhs);
}

template<dim_t L, typename T>
TDM_FORCE_INLINE vec<L, T> operator+(const vec<L, T>& v) {
    return v;
}

template<dim_t L, typename T>
TDM_FORCE_INLINE vec<L, T> operator-(vec<L, T> v) {
    return v.negate();
}

template<dim_t L, typename T, typename U>
TDM_FORCE_INLINE vec<L, T> operator+(const vec<L, T>& lhs, const vec<L, U>& rhs) {
    return impl::sum<vec<L, T>>(lhs, rhs);
}

template<dim_t L, typename T, typename U>
TDM_FORCE_INLINE vec<L, T> operator+(const vec<L, T>& lhs, U rhs) {
    return impl::sum<vec<L, T>>(lhs, rhs);
}

template<dim_t L, typename T, typename U>
TDM_FORCE_INLINE vec<L, T> operator+(T lhs, const vec<L, U>& rhs) {
    return impl::sum<vec<L, T>>(lhs, rhs);
}

template<dim_t L, typename T, typename U>
TDM_FORCE_INLINE vec<L, T> operator-(const vec<L, T>& lhs, const vec<L, U>& rhs) {
    return impl::difference<vec<L, T>>(lhs, rhs);
}

template<dim_t L, typename T, typename U>
TDM_FORCE_INLINE vec<L, T> operator-(const vec<L, T>& lhs, U rhs) {
    return impl::difference<vec<L, T>>(lhs, rhs);
}

template<dim_t L, typename T, typename U>
TDM_FORCE_INLINE vec<L, T> operator-(T lhs, const vec<L, U>& rhs) {
    return impl::difference<vec<L, T>>(lhs, rhs);
}

template<dim_t L, typename T, typename U>
TDM_FORCE_INLINE vec<L, T> operator*(const vec<L, T>& lhs, const vec<L, U>& rhs) {
    return impl::product<vec<L, T>>(lhs, rhs);
}

template<dim_t L, typename T, typename U>
TDM_FORCE_INLINE typename std::enable_if<std::is_arithmetic<U>::value, vec<L, T>>::type operator*(const vec<L, T>& lhs, U rhs) {
    return impl::product<vec<L, T>>(lhs, rhs);
}

template<dim_t L, typename T, typename U>
TDM_FORCE_INLINE typename std::enable_if<std::is_arithmetic<T>::value, vec<L, T>>::type operator*(T lhs, const vec<L, U>& rhs) {
    return impl::product<vec<L, T>>(lhs, rhs);
}

template<dim_t L, typename T, typename U>
TDM_FORCE_INLINE vec<L, T> operator/(const vec<L, T>& lhs, const vec<L, U>& rhs) {
    return impl::quotient<vec<L, T>>(lhs, rhs);
}

template<dim_t L, typename T, typename U>
TDM_FORCE_INLINE typename std::enable_if<std::is_arithmetic<U>::value, vec<L, T>>::type operator/(const vec<L, T>& lhs, U rhs) {
    return impl::quotient<vec<L, T>>(lhs, rhs);
}

template<dim_t L, typename T, typename U>
TDM_FORCE_INLINE typename std::enable_if<std::is_arithmetic<T>::value, vec<L, T>>::type operator/(T lhs, const vec<L, U>& rhs) {
    return impl::quotient<vec<L, T>>(lhs, rhs);
}

namespace impl {

// An integrator's element type: not arithmetic, which the forms above take, and not a vector, whose
// vector-by-vector form the forms below would otherwise tie with for a vector of vectors scaled by one of them.
// Whether such a T carries its element specialization is not detectable: the primary tdm::element is a hard error.
template<typename T>
struct is_custom_element : std::integral_constant<bool, !std::is_arithmetic<T>::value> {};

template<dim_t L, typename T>
struct is_custom_element<vec<L, T>> : std::false_type {};

}  // namespace impl

// A vector scaled by one value of its own element where that is an integrator's; a scalar element takes the arithmetic
// forms above, its bits unchanged.
template<dim_t L, typename T>
TDM_FORCE_INLINE typename std::enable_if<impl::is_custom_element<T>::value, vec<L, T>>::type operator*(const vec<L, T>& lhs,
                                                                                                       const T& rhs) {
    return impl::product<vec<L, T>>(lhs, rhs);
}

template<dim_t L, typename T>
TDM_FORCE_INLINE typename std::enable_if<impl::is_custom_element<T>::value, vec<L, T>>::type operator*(const T& lhs,
                                                                                                       const vec<L, T>& rhs) {
    return impl::product<vec<L, T>>(lhs, rhs);
}

template<dim_t L, typename T>
TDM_FORCE_INLINE typename std::enable_if<impl::is_custom_element<T>::value, vec<L, T>>::type operator/(const vec<L, T>& lhs,
                                                                                                       const T& rhs) {
    return impl::quotient<vec<L, T>>(lhs, rhs);
}

template<dim_t L, typename T>
TDM_FORCE_INLINE typename std::enable_if<impl::is_custom_element<T>::value, vec<L, T>>::type operator/(const T& lhs,
                                                                                                       const vec<L, T>& rhs) {
    return impl::quotient<vec<L, T>>(lhs, rhs);
}

}  // namespace tdm
