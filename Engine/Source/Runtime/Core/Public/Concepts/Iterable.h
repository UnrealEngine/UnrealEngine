// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/StdBeginEnd.h"

/**
 * Describes a type that can be iterated over using range-based for loops or standard algorithms.
 * The type must provide valid `begin` and `end` member functions, or be an array.
 */
struct CIterable
{
	template <typename T>
	auto Requires(T&& Val) -> decltype(
		UE::Begin((T&&)Val),
		UE::End((T&&)Val)
	);
};

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#include <iterator>
#endif
