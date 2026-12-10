// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// This is separate from Templates/IsFloatingPoint.h so that it can be included from
// UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0 blocks without triggering the header deprecation warning.
// Do not include this header directly.

/**
 * Traits class which tests if a type is floating point.
 */
template <typename T>
struct UE_DEPRECATED(6.0, "TIsFloatingPoint has been deprecated, please use std::is_floating_point or the UE::CFloatingPoint concept instead.") TIsFloatingPoint
{
	enum { Value = false };
};

template <> struct UE_DEPRECATED(6.0, "TIsFloatingPoint has been deprecated, please use std::is_floating_point or the UE::CFloatingPoint concept instead.") TIsFloatingPoint<float>       { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsFloatingPoint has been deprecated, please use std::is_floating_point or the UE::CFloatingPoint concept instead.") TIsFloatingPoint<double>      { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsFloatingPoint has been deprecated, please use std::is_floating_point or the UE::CFloatingPoint concept instead.") TIsFloatingPoint<long double> { enum { Value = true }; };

PRAGMA_DISABLE_DEPRECATION_WARNINGS
template <typename T> struct UE_DEPRECATED(6.0, "TIsFloatingPoint has been deprecated, please use std::is_floating_point or the UE::CFloatingPoint concept instead.") TIsFloatingPoint<const          T> { enum { Value = TIsFloatingPoint<T>::Value }; };
template <typename T> struct UE_DEPRECATED(6.0, "TIsFloatingPoint has been deprecated, please use std::is_floating_point or the UE::CFloatingPoint concept instead.") TIsFloatingPoint<      volatile T> { enum { Value = TIsFloatingPoint<T>::Value }; };
template <typename T> struct UE_DEPRECATED(6.0, "TIsFloatingPoint has been deprecated, please use std::is_floating_point or the UE::CFloatingPoint concept instead.") TIsFloatingPoint<const volatile T> { enum { Value = TIsFloatingPoint<T>::Value }; };
PRAGMA_ENABLE_DEPRECATION_WARNINGS
