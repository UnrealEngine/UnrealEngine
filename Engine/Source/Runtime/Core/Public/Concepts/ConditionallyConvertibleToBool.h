// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/SameAs.h"

namespace UE
{
	/**
	 * Concept which describes a type which is conditionally convertible to bool.
	 */
	template <typename T>
	concept CConditionallyConvertibleToBool =
		requires (const T& Val, bool bOther)
		{
			{ Val && bOther } -> UE::CSameAs<bool>;
		};
}
