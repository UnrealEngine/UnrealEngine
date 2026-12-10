// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// This is separate from Templates/IsIntegral.h so that it can be included from
// UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0 blocks without triggering the header deprecation warning.
// Do not include this header directly.

/**
 * Traits class which tests if a type is integral.
 */
template <typename T>
struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral
{
	enum { Value = false };
};

template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<         bool>      { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<         char>      { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<signed   char>      { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<unsigned char>      { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<         char16_t>  { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<         char32_t>  { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<         wchar_t>   { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<         short>     { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<unsigned short>     { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<         int>       { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<unsigned int>       { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<         long>      { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<unsigned long>      { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<         long long> { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<unsigned long long> { enum { Value = true }; };

PRAGMA_DISABLE_DEPRECATION_WARNINGS
template <typename T> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<const          T> { enum { Value = TIsIntegral<T>::Value }; };
template <typename T> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<      volatile T> { enum { Value = TIsIntegral<T>::Value }; };
template <typename T> struct UE_DEPRECATED(6.0, "TIsIntegral has been deprecated, please use std::is_integral or the UE::CIntegral concept instead.") TIsIntegral<const volatile T> { enum { Value = TIsIntegral<T>::Value }; };
PRAGMA_ENABLE_DEPRECATION_WARNINGS
