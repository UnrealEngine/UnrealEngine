// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <type_traits>

namespace UE
{
	/**
	 * Concept which is satisfied if T is a union type.
	 */
	template <typename T>
	concept CUnion = std::is_union_v<T>;
}
