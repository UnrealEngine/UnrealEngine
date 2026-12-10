// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// This is separate from Templates/IsSigned.h so that it can be included from
// UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0 blocks without triggering the header deprecation warning.
// Do not include this header directly.

/**
 * Traits class which tests if a type is a signed integral type.
 */
template <typename T>
struct UE_DEPRECATED(6.0, "TIsSigned has been deprecated, please use std::is_signed, std::is_unsigned or the UE::CSignedIntegral concept instead.") TIsSigned
{
	enum { Value = false };
};

template <> struct UE_DEPRECATED(6.0, "TIsSigned has been deprecated, please use std::is_signed, std::is_unsigned or the UE::CSignedIntegral concept instead.") TIsSigned<int8>  { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsSigned has been deprecated, please use std::is_signed, std::is_unsigned or the UE::CSignedIntegral concept instead.") TIsSigned<int16> { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsSigned has been deprecated, please use std::is_signed, std::is_unsigned or the UE::CSignedIntegral concept instead.") TIsSigned<int32> { enum { Value = true }; };
template <> struct UE_DEPRECATED(6.0, "TIsSigned has been deprecated, please use std::is_signed, std::is_unsigned or the UE::CSignedIntegral concept instead.") TIsSigned<int64> { enum { Value = true }; };

PRAGMA_DISABLE_DEPRECATION_WARNINGS
template <typename T> struct UE_DEPRECATED(6.0, "TIsSigned has been deprecated, please use std::is_signed, std::is_unsigned or the UE::CSignedIntegral concept instead.") TIsSigned<const          T> { enum { Value = TIsSigned<T>::Value }; };
template <typename T> struct UE_DEPRECATED(6.0, "TIsSigned has been deprecated, please use std::is_signed, std::is_unsigned or the UE::CSignedIntegral concept instead.") TIsSigned<      volatile T> { enum { Value = TIsSigned<T>::Value }; };
template <typename T> struct UE_DEPRECATED(6.0, "TIsSigned has been deprecated, please use std::is_signed, std::is_unsigned or the UE::CSignedIntegral concept instead.") TIsSigned<const volatile T> { enum { Value = TIsSigned<T>::Value }; };
PRAGMA_ENABLE_DEPRECATION_WARNINGS
