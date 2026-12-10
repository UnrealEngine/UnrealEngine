// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

UE_DEPRECATED_HEADER(6.0, "Templates/MakeSigned.h has been deprecated, please include <type_traits> and use std::make_signed instead.")

/**
 * Traits class which gets the signed version of an integer type.
 */
template <typename T>
struct UE_DEPRECATED(6.0, "TMakeSigned has been deprecated, please use std::make_signed instead.") TMakeSigned
{
	static_assert(sizeof(T) == 0, "Unsupported type in TMakeSigned<T>.");
};

PRAGMA_DISABLE_DEPRECATION_WARNINGS
template <typename T> struct UE_DEPRECATED(6.0, "TMakeSigned has been deprecated, please use std::make_signed instead.") TMakeSigned<const          T> { using Type = const          typename TMakeSigned<T>::Type; };
template <typename T> struct UE_DEPRECATED(6.0, "TMakeSigned has been deprecated, please use std::make_signed instead.") TMakeSigned<      volatile T> { using Type =       volatile typename TMakeSigned<T>::Type; };
template <typename T> struct UE_DEPRECATED(6.0, "TMakeSigned has been deprecated, please use std::make_signed instead.") TMakeSigned<const volatile T> { using Type = const volatile typename TMakeSigned<T>::Type; };
PRAGMA_ENABLE_DEPRECATION_WARNINGS

template <> struct UE_DEPRECATED(6.0, "TMakeSigned has been deprecated, please use std::make_signed instead.") TMakeSigned<int8  > { using Type = int8;  };
template <> struct UE_DEPRECATED(6.0, "TMakeSigned has been deprecated, please use std::make_signed instead.") TMakeSigned<uint8 > { using Type = int8;  };
template <> struct UE_DEPRECATED(6.0, "TMakeSigned has been deprecated, please use std::make_signed instead.") TMakeSigned<int16 > { using Type = int16; };
template <> struct UE_DEPRECATED(6.0, "TMakeSigned has been deprecated, please use std::make_signed instead.") TMakeSigned<uint16> { using Type = int16; };
template <> struct UE_DEPRECATED(6.0, "TMakeSigned has been deprecated, please use std::make_signed instead.") TMakeSigned<int32 > { using Type = int32; };
template <> struct UE_DEPRECATED(6.0, "TMakeSigned has been deprecated, please use std::make_signed instead.") TMakeSigned<uint32> { using Type = int32; };
template <> struct UE_DEPRECATED(6.0, "TMakeSigned has been deprecated, please use std::make_signed instead.") TMakeSigned<int64 > { using Type = int64; };
template <> struct UE_DEPRECATED(6.0, "TMakeSigned has been deprecated, please use std::make_signed instead.") TMakeSigned<uint64> { using Type = int64; };
