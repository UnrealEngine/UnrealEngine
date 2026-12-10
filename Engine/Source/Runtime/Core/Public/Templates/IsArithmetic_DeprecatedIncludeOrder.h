// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// This is separate from Templates/IsArithmetic.h so that it can be included from
// UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0 blocks without triggering the header deprecation warning.
// Do not include this header directly.

/**
 * Traits class which tests if a type is arithmetic.
 */
template <typename T>
struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic
{ 
	enum { Value = false };
};

template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<float>       { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<double>      { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<long double> { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<uint8>       { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<uint16>      { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<uint32>      { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<uint64>      { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<int8>        { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<int16>       { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<int32>       { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<int64>       { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<long>        { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<unsigned long> { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<bool>        { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<WIDECHAR>    { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<ANSICHAR>    { enum { Value = true }; };

PRAGMA_DISABLE_DEPRECATION_WARNINGS
template <typename T> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<const          T> { enum { Value = TIsArithmetic<T>::Value }; };
template <typename T> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<      volatile T> { enum { Value = TIsArithmetic<T>::Value }; };
template <typename T> struct UE_DEPRECATED(6.0, "TIsArithmetic has been deprecated, please use std::is_arithmetic or the UE::CArithmetic concept instead.") TIsArithmetic<const volatile T> { enum { Value = TIsArithmetic<T>::Value }; };
PRAGMA_ENABLE_DEPRECATION_WARNINGS
