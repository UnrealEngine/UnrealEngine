// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "tdm/Arithmetic.h"
#include "tdm/Types.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <type_traits>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace tdm {

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4521)
#endif

TDM_FORCE_INLINE constexpr double pi() {
    return 3.14159265358979323846;
}

template<typename T>
TDM_FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T>::type degrees(T radians) {
    static constexpr const auto c = static_cast<T>(180.0 / pi());
    return c * radians;
}

template<typename T>
TDM_FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T>::type radians(T degrees) {
    static constexpr const auto c = static_cast<T>(pi() / 180.0);
    return c * degrees;
}

template<typename T, typename TUnit>
struct ang {
    using value_type = T;

    value_type value;

    TDM_FORCE_INLINE ang() :
        value{} {
    }

    TDM_FORCE_INLINE explicit constexpr ang(value_type val) :
        value{val} {
    }

    TDM_FORCE_INLINE constexpr ang(const ang<value_type, TUnit>& other) :
        value{other.value} {
    }

    TDM_FORCE_INLINE ang<value_type, TUnit>& operator=(const ang<value_type, TUnit>& other) {
        value = other.value;
        return *this;
    }

    template<typename U,
             typename TTUnit = TUnit,
             typename V = T,
             typename std::enable_if<std::is_same<TTUnit, impl::degrees>::value && is_floating_point_element<V>::value>::type* =
                 nullptr>
    TDM_FORCE_INLINE explicit ang(const ang<U, impl::radians>& other) :
        value{value_type{static_cast<typename element<value_type>::type>(180.0 / tdm::pi())} *
              static_cast<value_type>(other.value)} {
    }

    template<typename U,
             typename TTUnit = TUnit,
             typename V = T,
             typename std::enable_if<std::is_same<TTUnit, impl::radians>::value && is_floating_point_element<V>::value>::type* =
                 nullptr>
    TDM_FORCE_INLINE explicit ang(const ang<U, impl::degrees>& other) :
        value{value_type{static_cast<typename element<value_type>::type>(tdm::pi() / 180.0)} *
              static_cast<value_type>(other.value)} {
    }

    TDM_FORCE_INLINE ang& operator+=(const ang& rhs) {
        value += rhs.value;
        return *this;
    }

    TDM_FORCE_INLINE ang& operator-=(const ang& rhs) {
        value -= rhs.value;
        return *this;
    }

    TDM_FORCE_INLINE ang& operator*=(value_type val) {
        value *= val;
        return *this;
    }

    TDM_FORCE_INLINE ang& operator/=(value_type val) {
        value /= val;
        return *this;
    }

    TDM_FORCE_INLINE ang operator-() const {
        return ang{-value};
    }
};

#ifdef _MSC_VER
    #pragma warning(pop)
#endif

template<typename T, typename TUnit>
TDM_FORCE_INLINE bool operator==(const ang<T, TUnit>& lhs, const ang<T, TUnit>& rhs) {
    return lhs.value == rhs.value;
}

template<typename T, typename TUnit>
TDM_FORCE_INLINE bool operator!=(const ang<T, TUnit>& lhs, const ang<T, TUnit>& rhs) {
    return !(lhs == rhs);
}

template<typename T, typename TUnit>
TDM_FORCE_INLINE ang<T, TUnit> operator+(const ang<T, TUnit>& lhs, const ang<T, TUnit>& rhs) {
    return impl::sum<ang<T, TUnit>>(lhs, rhs);
}

template<typename T, typename TUnit>
TDM_FORCE_INLINE ang<T, TUnit> operator-(const ang<T, TUnit>& lhs, const ang<T, TUnit>& rhs) {
    return impl::difference<ang<T, TUnit>>(lhs, rhs);
}

template<typename T, typename TUnit>
TDM_FORCE_INLINE ang<T, TUnit> operator*(const ang<T, TUnit>& lhs, T rhs) {
    return impl::product<ang<T, TUnit>>(lhs, rhs);
}

template<typename T, typename TUnit>
TDM_FORCE_INLINE ang<T, TUnit> operator*(T lhs, const ang<T, TUnit>& rhs) {
    return impl::product<ang<T, TUnit>>(rhs, lhs);
}

template<typename T, typename TUnit>
TDM_FORCE_INLINE ang<T, TUnit> operator/(const ang<T, TUnit>& lhs, T rhs) {
    return impl::quotient<ang<T, TUnit>>(lhs, rhs);
}

namespace ang_literals {

TDM_FORCE_INLINE constexpr fdeg operator""_fdeg(long double angle) {
    return fdeg{static_cast<float>(angle)};
}

TDM_FORCE_INLINE constexpr frad operator""_frad(long double angle) {
    return frad{static_cast<float>(angle)};
}

}  // namespace ang_literals

}  // namespace tdm
