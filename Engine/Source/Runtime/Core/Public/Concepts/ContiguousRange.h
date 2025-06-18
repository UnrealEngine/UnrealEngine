// Copyright Epic Games, Inc. All Rights Reserved. ** 

#pragma once

#include "Concepts/Integral.h"
#include "Concepts/Pointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE
{
	/**
	 * Concept which describes a contiguous range of elements.
	 */
	template <typename T>
	concept CContiguousRange =
		requires (const T& Range)
		{
			{ GetData(Range) } -> CPointer;
			{ GetNum(Range) } -> CIntegral;
		};
}
