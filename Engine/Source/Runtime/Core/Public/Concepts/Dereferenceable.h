// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/LValueReference.h"

namespace UE
{
	/**
	 * Concept which describes a type which is dereferenceable to obtain an lvalue reference to another object.
	 */
	template <typename T>
	concept CDereferenceable =
		requires(const T& Val)
		{
			{ *Val } -> UE::CLValueReference;
		};
}
