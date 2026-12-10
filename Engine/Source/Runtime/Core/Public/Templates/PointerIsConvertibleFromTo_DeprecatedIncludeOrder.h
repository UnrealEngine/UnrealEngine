// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/StaticAssertCompleteType.h"
#include "Templates/LosesQualifiersFromTo.h"
#include <type_traits>

// This is separate from Templates/PointerIsConvertibleFromTo.h so that it can be included from
// UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0 blocks without triggering the header deprecation warning.
// Do not include this header directly.

namespace UE::Core::Private::PointerIsConvertibleFromTo
{
	template <typename From, typename To, typename NoCVFrom = std::remove_cv_t<From>, typename NoCVTo = std::remove_cv_t<To>>
	struct TImpl
	{
	private:
		static uint8  Test(...);
		static uint16 Test(To*);

		UE_STATIC_ASSERT_COMPLETE_TYPE(From, "TPointerIsConvertibleFromTo must not be instantiated with incomplete types");
		UE_STATIC_ASSERT_COMPLETE_TYPE(To,   "TPointerIsConvertibleFromTo must not be instantiated with incomplete types");

	public:
		enum { Value = sizeof(Test((From*)nullptr)) - 1 };
	};

	template <typename From, typename To, typename NoCVFrom>
	struct TImpl<From, To, NoCVFrom, NoCVFrom>
	{
		// cv T* to cv T* conversions are always allowed as long as no CVs are lost
		enum { Value = !TLosesQualifiersFromTo_V<From, To> };
	};

	template <typename From, typename To, typename NoCVFrom>
	struct TImpl<From, To, NoCVFrom, void>
	{
		// cv T* to cv void* conversions are always allowed as long as no CVs are lost
		enum { Value = !TLosesQualifiersFromTo_V<From, To> };
	};

	template <typename From, typename To>
	struct TImpl<From, To, void, void>
	{
		// cv void* to cv void* conversions are always allowed as long as no CVs are lost
		enum { Value = !TLosesQualifiersFromTo_V<From, To> };
	};

	template <typename From, typename To, typename NoCVTo>
	struct TImpl<From, To, void, NoCVTo>
	{
		// cv void* to cv not_void* conversions are never legal
		enum { Value = false };
	};
}

/**
 * Tests if a From* is convertible to a To*
 **/
template <typename From, typename To>
struct UE_DEPRECATED(6.0, "TPointerIsConvertibleFromTo has been deprecated, please use the UE::CPointerConvertibleTo concept instead.") TPointerIsConvertibleFromTo : UE::Core::Private::PointerIsConvertibleFromTo::TImpl<From, To>
{
};
