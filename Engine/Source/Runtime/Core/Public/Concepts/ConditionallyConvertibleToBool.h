// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE
{
	/**
	 * Concept which describes a type which is conditionally convertible to bool.
	 */
	template <typename T>
	concept CConditionallyConvertibleToBool =
		requires (const T& Val)
		{
			Val ? 1 : 0;
		};
}
