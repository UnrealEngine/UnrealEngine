// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "tdm/Arithmetic.h"
#include "tdm/Types.h"
#include "tdm/Vec.h"

namespace tdm {

namespace impl {

template<typename...>
struct is_all_scalar : std::false_type {};

template<>
struct is_all_scalar<> : std::false_type {};

template<typename T>
struct is_all_scalar<T> : std::is_scalar<T> {};

template<typename T>
struct is_all_scalar<T, T> : std::is_scalar<T> {};

template<typename T, typename... Us>
struct is_all_scalar<T, T, Us...> : is_all_scalar<T, Us...> {};

}  // namespace impl

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<C, R, T> transpose(const mat<R, C, T>& m);

template<dim_t N, typename T>
TDM_INLINE typename std::enable_if<is_floating_point_element<T>::value, mat<N, N, T>>::type inverse(const mat<N, N, T>& m);

template<dim_t R, dim_t C, typename T>
struct mat {
    using value_type = T;
    using row_type = vec<C, value_type>;
    using column_type = vec<R, value_type>;

    TDM_FORCE_INLINE static constexpr dim_t rows() {
        return column_type::dimensions();
    }

    TDM_FORCE_INLINE static constexpr dim_t columns() {
        return row_type::dimensions();
    }

private:
    row_type values[R];

public:
    TDM_FORCE_INLINE mat() :
        values{} {
    }

    ~mat() = default;

    TDM_FORCE_INLINE mat(const mat&) = default;
    TDM_FORCE_INLINE mat& operator=(const mat&) = default;

    TDM_FORCE_INLINE mat(mat&&) = default;
    TDM_FORCE_INLINE mat& operator=(mat&&) = default;

    template<typename U, typename std::enable_if<std::is_scalar<U>::value>::type* = nullptr>
    TDM_FORCE_INLINE explicit mat(U scalar) {
        for (dim_t ri = {}; ri < R; ++ri) {
            values[ri] = row_type{scalar};
        }
    }

    template<typename... Us,
             typename std::enable_if<(sizeof...(Us) == R * C) && impl::is_all_scalar<Us...>::value>::type* = nullptr>
    TDM_FORCE_INLINE mat(Us... scalars) {
        T tmp[sizeof...(Us)] = {static_cast<T>(scalars)...};
        for (dim_t ri = {}; ri < R; ++ri) {
            for (dim_t ci = {}; ci < C; ++ci) {
                values[ri][ci] = tmp[ri * C + ci];
            }
        }
    }

    template<typename U>
    TDM_FORCE_INLINE mat(const mat<R, C, U>& rhs) {
        for (dim_t ri = {}; ri < R; ++ri) {
            values[ri] = rhs[ri];
        }
    }

    template<typename U>
    TDM_FORCE_INLINE mat& operator=(const mat<R, C, U>& rhs) {
        return operator=(mat<R, C, T>{rhs});
    }

    // Each row initialized from its argument in place: a row of the matrix's own element copies once, another
    // element's converts through vec's converting constructor.
    template<typename... Us, typename std::enable_if<sizeof...(Us) == R>::type* = nullptr>
    TDM_FORCE_INLINE mat(const vec<C, Us>&... vs) :
        values{vs...} {
    }

    template<typename... Us, typename std::enable_if<sizeof...(Us) == R>::type* = nullptr>
    TDM_FORCE_INLINE static mat from_rows(const vec<C, Us>&... vs) {
        return mat{vs...};
    }

    template<typename... Us, typename std::enable_if<sizeof...(Us) == C>::type* = nullptr>
    TDM_FORCE_INLINE static mat from_columns(const vec<R, Us>&... vs) {
        mat<sizeof...(vs), R, T> tmp{vs...};
        return tdm::transpose(tmp);
    }

    template<typename U, typename..., dim_t H = R, dim_t W = C>
    TDM_FORCE_INLINE static typename std::enable_if<H == W, mat>::type diagonal(U scalar) {
        mat ret;
        for (dim_t ri = {}; ri < R; ++ri) {
            ret[ri][ri] = scalar;
        }
        return ret;
    }

    template<typename U, typename..., dim_t H = R, dim_t W = C>
    TDM_FORCE_INLINE static typename std::enable_if<H == W, mat>::type diagonal(const vec<W, U>& scalars) {
        mat ret;
        for (dim_t ri = {}; ri < R; ++ri) {
            ret[ri][ri] = scalars[ri];
        }
        return ret;
    }

    template<typename... Us, dim_t H = R, dim_t W = C>
    TDM_FORCE_INLINE static typename std::enable_if<(H == W) && (sizeof...(Us) == H), mat>::type diagonal(Us... scalars) {
        return diagonal(vec<R, T>{scalars...});
    }

    template<typename..., dim_t H = R, dim_t W = C>
    TDM_FORCE_INLINE static typename std::enable_if<H == W, mat>::type identity() {
        return diagonal(T{static_cast<typename element<T>::type>(1)});
    }

    TDM_FORCE_INLINE row_type& operator[](dim_t index) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-array-to-pointer-decay,hicpp-no-array-decay)
        assert(index < rows());
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-constant-array-index)
        return values[index];
    }

    TDM_FORCE_INLINE const row_type& operator[](dim_t index) const {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-array-to-pointer-decay,hicpp-no-array-decay)
        assert(index < rows());
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-constant-array-index)
        return values[index];
    }

    TDM_FORCE_INLINE T& operator()(dim_t rowIndex, dim_t colIndex) {
        return operator[](rowIndex)[colIndex];
    }

    TDM_FORCE_INLINE const T& operator()(dim_t rowIndex, dim_t colIndex) const {
        return operator[](rowIndex)[colIndex];
    }

    TDM_FORCE_INLINE mat& operator++() {
        for (dim_t ri = {}; ri < R; ++ri) {
            ++values[ri];
        }
        return *this;
    }

    TDM_FORCE_INLINE mat& operator--() {
        for (dim_t ri = {}; ri < R; ++ri) {
            --values[ri];
        }
        return *this;
    }

    template<typename U>
    TDM_FORCE_INLINE mat& operator+=(U rhs) {
        for (dim_t ri = {}; ri < R; ++ri) {
            values[ri] += rhs;
        }
        return *this;
    }

    template<typename U>
    TDM_FORCE_INLINE mat& operator+=(const mat<R, C, U>& rhs) {
        for (dim_t ri = {}; ri < R; ++ri) {
            values[ri] += rhs[ri];
        }
        return *this;
    }

    TDM_FORCE_INLINE mat& operator+=(const mat& rhs) {
        return operator+= <T>(rhs);
    }

    template<typename U>
    TDM_FORCE_INLINE mat& operator-=(U rhs) {
        for (dim_t ri = {}; ri < R; ++ri) {
            values[ri] -= rhs;
        }
        return *this;
    }

    template<typename U>
    TDM_FORCE_INLINE mat& operator-=(const mat<R, C, U>& rhs) {
        for (dim_t ri = {}; ri < R; ++ri) {
            values[ri] -= rhs[ri];
        }
        return *this;
    }

    TDM_FORCE_INLINE mat& operator-=(const mat& rhs) {
        return operator-= <T>(rhs);
    }

    template<typename U>
    TDM_FORCE_INLINE mat& operator*=(U rhs) {
        for (dim_t ri = {}; ri < R; ++ri) {
            values[ri] *= rhs;
        }
        return *this;
    }

    template<typename U>
    TDM_FORCE_INLINE mat& operator*=(const mat<R, C, U>& rhs) {
        return (*this = *this * rhs);
    }

    TDM_FORCE_INLINE mat& operator*=(const mat& rhs) {
        return operator*= <T>(rhs);
    }

    template<typename U>
    TDM_FORCE_INLINE mat& operator/=(U rhs) {
        for (dim_t ri = {}; ri < R; ++ri) {
            values[ri] /= rhs;
        }
        return *this;
    }

    // A division by a matrix multiplies by its inverse, so over a floating-point element only, as inverse is. The
    // integral form is deleted, not absent: the scalar form above would otherwise take the matrix as its scalar and
    // fail in its body. The same-type form below is no template and cannot be refused at the call: over an integral
    // element it reaches the deleted form one call in.
    template<typename U>
    TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<U>::value, mat&>::type
    operator/=(const mat<R, C, U>& rhs) {
        return operator*=(inverse(rhs));
    }

    template<typename U>
    typename std::enable_if<!is_floating_point_element<U>::value, mat&>::type operator/=(const mat<R, C, U>& rhs) = delete;

    TDM_FORCE_INLINE mat& operator/=(const mat& rhs) {
        return operator/= <T>(rhs);
    }

    template<typename..., dim_t H = R, dim_t W = C>
    TDM_FORCE_INLINE typename std::enable_if<H == W, mat&>::type transpose() {
        return (*this = tdm::transpose(*this));
    }

    TDM_FORCE_INLINE mat& negate() {
        for (dim_t ri = {}; ri < R; ++ri) {
            values[ri].negate();
        }
        return *this;
    }

    TDM_FORCE_INLINE row_type row(dim_t index) const {
        return operator[](index);
    }

    TDM_FORCE_INLINE column_type column(dim_t index) const {
        column_type col;
        for (dim_t ri = {}; ri < R; ++ri) {
            col[ri] = values[ri][index];
        }
        return col;
    }

    template<dim_t H, dim_t W>
    TDM_FORCE_INLINE typename std::enable_if<(H > 1 && W > 1 && H <= R && W <= C), mat<H, W, T>>::type submat(dim_t y,
                                                                                                              dim_t x) const {
        assert(H + y <= rows());
        assert(W + x <= columns());
        mat<H, W, T> ret;
        for (dim_t ri = {}; ri < H; ++ri) {
            for (dim_t ci = {}; ci < W; ++ci) {
                ret[ri][ci] = values[y + ri][x + ci];
            }
        }
        return ret;
    }
};

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE bool operator==(const mat<R, C, T>& lhs, const mat<R, C, T>& rhs) {
    bool retval = true;
    for (dim_t ri = {}; ri < R; ++ri) {
        retval = retval && (lhs[ri] == rhs[ri]);
    }
    return retval;
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE bool operator!=(const mat<R, C, T>& lhs, const mat<R, C, T>& rhs) {
    return !(lhs == rhs);
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<R, C, T> operator+(const mat<R, C, T>& m) {
    return m;
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<R, C, T> operator-(const mat<R, C, T>& m) {
    mat<R, C, T> ret{m};
    ret.negate();
    return ret;
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<R, C, T> operator+(const mat<R, C, T>& lhs, T rhs) {
    return impl::sum<mat<R, C, T>>(lhs, rhs);
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<R, C, T> operator+(T lhs, const mat<R, C, T>& rhs) {
    return impl::sum<mat<R, C, T>>(lhs, rhs);
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<R, C, T> operator+(const mat<R, C, T>& lhs, const mat<R, C, T>& rhs) {
    return impl::sum<mat<R, C, T>>(lhs, rhs);
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<R, C, T> operator-(const mat<R, C, T>& lhs, T rhs) {
    return impl::difference<mat<R, C, T>>(lhs, rhs);
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<R, C, T> operator-(T lhs, const mat<R, C, T>& rhs) {
    return impl::difference<mat<R, C, T>>(lhs, rhs);
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<R, C, T> operator-(const mat<R, C, T>& lhs, const mat<R, C, T>& rhs) {
    return impl::difference<mat<R, C, T>>(lhs, rhs);
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<R, C, T> operator*(const mat<R, C, T>& lhs, T rhs) {
    return impl::product<mat<R, C, T>>(lhs, rhs);
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<R, C, T> operator*(T lhs, const mat<R, C, T>& rhs) {
    return impl::product<mat<R, C, T>>(rhs, lhs);
}

template<dim_t R, dim_t C, typename T>
TDM_INLINE typename mat<R, C, T>::row_type operator*(const typename mat<R, C, T>::column_type& lhs, const mat<R, C, T>& rhs) {
    using row_type = typename mat<R, C, T>::row_type;
    row_type ret;
    for (dim_t ri = {}; ri < R; ++ri) {
        ret += (rhs[ri] * row_type{lhs[ri]});
    }
    return ret;
}

template<dim_t R, dim_t C, typename T>
TDM_INLINE typename mat<R, C, T>::column_type operator*(const mat<R, C, T>& lhs, const typename mat<R, C, T>::row_type& rhs) {
    using column_type = typename mat<R, C, T>::column_type;
    column_type ret;
    for (dim_t ci = {}; ci < C; ++ci) {
        ret += (lhs.column(ci) * column_type{rhs[ci]});
    }
    return ret;
}

template<dim_t R, dim_t S, dim_t C, typename T>
TDM_INLINE mat<R, C, T> operator*(const mat<R, S, T>& lhs, const mat<S, C, T>& rhs) {
    mat<R, C, T> ret;
    for (dim_t ri = {}; ri < R; ++ri) {
        ret[ri] = (lhs[ri] * rhs);
    }
    return ret;
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<R, C, T> operator/(const mat<R, C, T>& lhs, T rhs) {
    return impl::quotient<mat<R, C, T>>(lhs, rhs);
}

// No componentwise matrix-by-matrix compound exists (`/=` multiplies by the inverse), so the rows divide here.
template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE mat<R, C, T> operator/(T lhs, const mat<R, C, T>& rhs) {
    mat<R, C, T> quotient{rhs};
    for (dim_t ri = {}; ri < R; ++ri) {
        quotient[ri] = lhs / quotient[ri];
    }
    return quotient;
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, typename mat<R, C, T>::row_type>::type
operator/(const typename mat<R, C, T>::column_type& lhs, const mat<R, C, T>& rhs) {
    return (lhs * inverse(rhs));
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, typename mat<R, C, T>::column_type>::type
operator/(const mat<R, C, T>& lhs, const typename mat<R, C, T>::row_type& rhs) {
    return (inverse(lhs) * rhs);
}

template<dim_t R, dim_t C, typename T>
TDM_FORCE_INLINE typename std::enable_if<is_floating_point_element<T>::value, mat<R, C, T>>::type
operator/(const mat<R, C, T>& lhs, const mat<R, C, T>& rhs) {
    return impl::quotient<mat<R, C, T>>(lhs, rhs);
}

}  // namespace tdm
