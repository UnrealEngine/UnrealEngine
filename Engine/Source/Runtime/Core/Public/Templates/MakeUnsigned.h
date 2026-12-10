// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

UE_DEPRECATED_HEADER(6.0, "Templates/MakeUnsigned.h has been deprecated, please include <type_traits> and use std::make_unsigned instead.")

/**
 * Traits class which gets the unsigned version of an integer type.
 */
template <typename T>
struct UE_DEPRECATED(6.0, "TMakeUnsigned has been deprecated, please use std::make_unsigned instead.") TMakeUnsigned
{
	static_assert(sizeof(T) == 0, "Unsupported type in TMakeUnsigned<T>.");
};

PRAGMA_DISABLE_DEPRECATION_WARNINGS
template <typename T> struct UE_DEPRECATED(6.0, "TMakeUnsigned has been deprecated, please use std::make_unsigned instead.") TMakeUnsigned<const          T> { using Type = const          typename TMakeUnsigned<T>::Type; };
template <typename T> struct UE_DEPRECATED(6.0, "TMakeUnsigned has been deprecated, please use std::make_unsigned instead.") TMakeUnsigned<      volatile T> { using Type =       volatile typename TMakeUnsigned<T>::Type; };
template <typename T> struct UE_DEPRECATED(6.0, "TMakeUnsigned has been deprecated, please use std::make_unsigned instead.") TMakeUnsigned<const volatile T> { using Type = const volatile typename TMakeUnsigned<T>::Type; };
PRAGMA_ENABLE_DEPRECATION_WARNINGS

template <> struct UE_DEPRECATED(6.0, "TMakeUnsigned has been deprecated, please use std::make_unsigned instead.") TMakeUnsigned<int8  > { using Type = uint8;  };
template <> struct UE_DEPRECATED(6.0, "TMakeUnsigned has been deprecated, please use std::make_unsigned instead.") TMakeUnsigned<uint8 > { using Type = uint8;  };
template <> struct UE_DEPRECATED(6.0, "TMakeUnsigned has been deprecated, please use std::make_unsigned instead.") TMakeUnsigned<int16 > { using Type = uint16; };
template <> struct UE_DEPRECATED(6.0, "TMakeUnsigned has been deprecated, please use std::make_unsigned instead.") TMakeUnsigned<uint16> { using Type = uint16; };
template <> struct UE_DEPRECATED(6.0, "TMakeUnsigned has been deprecated, please use std::make_unsigned instead.") TMakeUnsigned<int32 > { using Type = uint32; };
template <> struct UE_DEPRECATED(6.0, "TMakeUnsigned has been deprecated, please use std::make_unsigned instead.") TMakeUnsigned<uint32> { using Type = uint32; };
template <> struct UE_DEPRECATED(6.0, "TMakeUnsigned has been deprecated, please use std::make_unsigned instead.") TMakeUnsigned<int64 > { using Type = uint64; };
template <> struct UE_DEPRECATED(6.0, "TMakeUnsigned has been deprecated, please use std::make_unsigned instead.") TMakeUnsigned<uint64> { using Type = uint64; };
