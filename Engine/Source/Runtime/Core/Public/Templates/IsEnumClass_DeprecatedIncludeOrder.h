// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/AndOrNot.h"

// This is separate from Templates/IsEnumClass.h so that it can be included from
// UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0 blocks without triggering the header deprecation warning.
// Do not include this header directly.

namespace UE::Core::Private::IsEnumClass
{
	template <typename T>
	struct TIsEnumConvertibleToInt
	{
		static char (&Resolve(int))[2];
		static char Resolve(...);

		enum { Value = sizeof(Resolve(T())) - 1 };
	};
}

/**
 * Traits class which tests if a type is an enum class.
 */
template <typename T>
struct UE_DEPRECATED(6.0, "TIsEnumClass has been deprecated, please use the UE::CScopedEnum concept instead.") TIsEnumClass
{ 
	enum { Value = ::TAndValue<__is_enum(T), ::TNot<::UE::Core::Private::IsEnumClass::TIsEnumConvertibleToInt<T>>>::Value };
};
