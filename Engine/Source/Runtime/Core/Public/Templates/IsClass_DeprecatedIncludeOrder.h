// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// This is separate from Templates/IsClass.h so that it can be included from
// UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0 blocks without triggering the header deprecation warning.
// Do not include this header directly.

/**
 * Determines if T is a struct/class type
 */
template <typename T>
struct UE_DEPRECATED(6.0, "TIsClass has been deprecated, please use std::is_class or the UE::CClass concept instead.") TIsClass
{
private:
	template <typename U> static uint16 Func(int U::*);
	template <typename U> static uint8  Func(...);

public:
	enum { Value = !__is_union(T) && sizeof(Func<T>(0)) - 1 };
};
