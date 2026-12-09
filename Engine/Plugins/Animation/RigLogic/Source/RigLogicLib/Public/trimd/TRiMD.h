// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "trimd/Platform.h"
// Includes that go after platform detection macros
#include "trimd/AVX.h"
#include "trimd/AVX512.h"
#include "trimd/CPUFeatures.h"
#include "trimd/NEON.h"
#include "trimd/SSE.h"
#include "trimd/Scalar.h"

namespace trimd {

// The element-wise math over the vector types. Each backend declares, on its own vector types beside `abs` and
// `andnot`: `select(condition, a, b)` (each element of `a` where the condition element is set, all ones as the
// comparisons produce, of `b` where it is clear), `copysign(magnitude, sign)` (each element of `magnitude` under the
// sign bit of `sign`'s), the IEEE `sqrt` (`rsqrt` stays the estimate), unary minus (the sign bit flipped), and `sin`,
// `cos`, `asin`, `acos` and `atan2`, the platform libm per element through `impl::apply` (Utils.h). An unqualified call
// on a vector finds them by argument-dependent lookup, so a template written for scalars, `using std::sqrt; sqrt(x);`,
// instantiates over a vector unchanged; `select`, `copysign`, `sqrt` and the libm functions are hoisted below beside
// the other primitives, so a call qualified `trimd::sin(v)` names every tier's overload as well. Under one floating
// point model the scalar, SSE, AVX, AVX-512 and NEON vectors agree to the bit: the same IEEE operation, or the same
// libm call, on every element of every backend. `scalar::T32` is the one-lane form of the same set, so a one-lane path
// agrees with the vectors likewise; `F32` / `F32Fast` and `I32` / `I32Fast` alias its float and int32 forms' two models
// in every build. `LaneOf<TVec>` is a lane vector's one-lane form under the vector's FP model, so a template
// instantiated over `LaneOf<TVec>` beside one over `TVec` is the same arm's symbol: the SSE module's `TF128<Mode, 1>`
// for its own vectors and the AVX and AVX-512 vectors stacked on them, the scalar lane for the scalar tier, for NEON
// (NEON.h states the measurement) and for any integer element.
// Beside the float vectors each module has its integer (`TI128`, `TI256`, `TI512`; the scalar module's is
// `T128<std::int32_t>`) and double (`TD128`, `TD256`, `TD512`) lane vectors, aliased below the way the floats are (Scalar.h
// describes both). `convert<To>(v)` and `bitcast<To>(v)` (Utils.h) take a float vector to the integer vector of its width
// and FP model and back, by value and by bits, and `convert` a float, double or integer vector to and from its `Mask<N>`
// (Utils.h), under which every vector's `alignedStore` and `unalignedStore` write their set lanes alone. `rcp`, `min` and `max`
// are on every float and double vector, hoisted below beside the other primitives with the modules' `bitcast` overloads.
// `F256{lo, hi}` builds the TU's F256 from two of its F128.

using F32 = scalar::F32;
using F32Fast = scalar::F32Fast;
using I32 = scalar::I32;
using I32Fast = scalar::I32Fast;

template<typename TVec>
using LaneOf = typename impl::LaneOf<TVec>::type;

// `Meta`, the last parameter of every vector type and of `Mask`, is a type the user supplies and may give members of
// their own: carried, exposed as `meta`, never read. No member, no storage, no behaviour: sizeof, alignof and every
// operation's bits are the register's whichever Meta it is, and the default, void, is what every spelling without it
// names. A free function yields the Meta it received, `LaneOf` names the one-lane form of the same Meta, a composite
// carries its halves' and `convert` takes a target of the source's, so two Metas are two types that no operation
// mixes; `bitcast`, the bits into any type of the size, re-stamps as it crosses the FP model.

#if defined(TRIMD_ENABLE_SSE)
using F128 = sse::F128;
using F128Fast = sse::F128Fast;
using sse::abs;
using sse::acos;
using sse::andnot;
using sse::asin;
using sse::atan2;
using sse::copysign;
using sse::cos;
using sse::fma;
using sse::max;
using sse::min;
using sse::rcp;
using sse::rsqrt;
using sse::select;
using sse::sin;
using sse::sqrt;
using sse::transpose;
#elif defined(TRIMD_ENABLE_NEON)
using F128 = neon::F128;
using F128Fast = neon::F128Fast;
using neon::abs;
using neon::acos;
using neon::andnot;
using neon::asin;
using neon::atan2;
using neon::copysign;
using neon::cos;
using neon::fma;
using neon::max;
using neon::min;
using neon::rcp;
using neon::rsqrt;
using neon::select;
using neon::sin;
using neon::sqrt;
using neon::transpose;
#else
using F128 = scalar::F128;
using F128Fast = scalar::F128Fast;
#endif  // TRIMD_ENABLE_SSE

#if defined(TRIMD_ENABLE_AVX)
using F256 = avx::F256;
using F256Fast = avx::F256Fast;
using avx::abs;
using avx::acos;
using avx::andnot;
using avx::asin;
using avx::atan2;
using avx::copysign;
using avx::cos;
using avx::fma;
using avx::max;
using avx::min;
using avx::rcp;
using avx::rsqrt;
using avx::select;
using avx::sin;
using avx::sqrt;
using avx::transpose;
#else
using F256 = fallback::T256<F128>;
using F256Fast = fallback::T256<F128Fast>;
#endif  // TRIMD_ENABLE_AVX

#if defined(TRIMD_ENABLE_AVX512)
using F512 = avx512::F512;
using F512Fast = avx512::F512Fast;
using avx512::abs;
using avx512::acos;
using avx512::andnot;
using avx512::asin;
using avx512::atan2;
using avx512::copysign;
using avx512::cos;
using avx512::fma;
using avx512::max;
using avx512::min;
using avx512::rcp;
using avx512::rsqrt;
using avx512::select;
using avx512::sin;
using avx512::sqrt;
#else
using F512 = fallback::T512<F256>;
using F512Fast = fallback::T512<F256Fast>;
#endif  // TRIMD_ENABLE_AVX512

// The double lane vectors (trimd/Scalar.h), the widest native one per width as for the floats; NEON's exist on AArch64.
#if defined(TRIMD_ENABLE_SSE)
using D128 = sse::D128;
using D128Fast = sse::D128Fast;
#elif defined(TRIMD_ENABLE_NEON) && defined(TRIMD_PLATFORM_ARM64)
using D128 = neon::D128;
using D128Fast = neon::D128Fast;
#else
using D128 = scalar::D128;
using D128Fast = scalar::D128Fast;
#endif  // TRIMD_ENABLE_SSE

#if defined(TRIMD_ENABLE_AVX)
using D256 = avx::D256;
using D256Fast = avx::D256Fast;
#else
using D256 = fallback::T256<D128>;
using D256Fast = fallback::T256<D128Fast>;
#endif  // TRIMD_ENABLE_AVX

#if defined(TRIMD_ENABLE_AVX512)
using D512 = avx512::D512;
using D512Fast = avx512::D512Fast;
#else
using D512 = fallback::T512<D256>;
using D512Fast = fallback::T512<D256Fast>;
#endif  // TRIMD_ENABLE_AVX512

// The 32-bit integer lane vectors (trimd/Scalar.h), the widest native one per width as for the floats; AVX.h states
// which the AVX module has with and without AVX2.
#if defined(TRIMD_ENABLE_SSE)
using I128 = sse::I128;
using I128Fast = sse::I128Fast;
#elif defined(TRIMD_ENABLE_NEON)
using I128 = neon::I128;
using I128Fast = neon::I128Fast;
#else
using I128 = scalar::I128;
using I128Fast = scalar::I128Fast;
#endif  // TRIMD_ENABLE_SSE

#if defined(TRIMD_ENABLE_AVX) && defined(TRIMD_HAS_AVX2)
using I256 = avx::I256;
using I256Fast = avx::I256Fast;
using avx::bitcast;
#elif defined(TRIMD_ENABLE_SSE)
using I256 = sse::I256;
using I256Fast = sse::I256Fast;
#elif defined(TRIMD_ENABLE_NEON)
using I256 = neon::I256;
using I256Fast = neon::I256Fast;
#else
using I256 = scalar::I256;
using I256Fast = scalar::I256Fast;
#endif  // TRIMD_ENABLE_AVX && TRIMD_HAS_AVX2

#if defined(TRIMD_ENABLE_AVX512)
using I512 = avx512::I512;
using I512Fast = avx512::I512Fast;
using avx512::bitcast;
#else
using I512 = fallback::T512<I256>;
using I512Fast = fallback::T512<I256Fast>;
#endif  // TRIMD_ENABLE_AVX512

#if defined(TRIMD_ENABLE_SSE)
using sse::bitcast;
#elif defined(TRIMD_ENABLE_NEON)
using neon::bitcast;
#endif  // TRIMD_ENABLE_SSE
using fallback::bitcast;

using scalar::abs;
using scalar::acos;
using scalar::andnot;
using scalar::asin;
using scalar::atan2;
using scalar::copysign;
using scalar::cos;
using scalar::fma;
using scalar::max;
using scalar::min;
using scalar::rcp;
using scalar::rsqrt;
using scalar::select;
using scalar::sin;
using scalar::sqrt;
using scalar::transpose;

}  // namespace trimd
