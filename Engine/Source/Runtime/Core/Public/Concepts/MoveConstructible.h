// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/CompleteType.h"
#include <type_traits>

namespace UE
{
	/**
	 * Concept which describes a type which is move-constructible.
	 */
	template <typename T>
	concept CMoveConstructible =
		UE::CCompleteType<T> &&
		std::is_move_constructible_v<T>; // We don't route the cv-qualified type through an impl concept as is usual
		                                 // because moves are done on non-const, non-volatile objects.
}
