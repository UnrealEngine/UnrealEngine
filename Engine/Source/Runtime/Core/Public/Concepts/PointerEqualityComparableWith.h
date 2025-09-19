// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE
{
	/**
	 * Concept which describes two types which can be compared for equality as pointers.
	 */
	template <typename T, typename U>
	concept CPointerEqualityComparableWith =
		requires(T* Lhs, U* Rhs)
		{
			Lhs == Rhs;
		};
}
