// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/StdBeginEnd.h"

namespace UE
{
	/**
	 * Concept which is satisfied if UE::Begin and UE::End can be called on an lvalue of type T.
	 */
	template <typename T>
	concept CIterable = requires(T&& Range)
	{
		UE::Begin(Range);
		UE::End(Range);
	};
}

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#include <iterator>
#endif
