// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <type_traits>

namespace UE
{
	/**
	 * Concept which describes a scoped enum type (aka. enum class).
	 */
	template <typename T>
	concept CScopedEnum = std::is_enum_v<T> && !std::is_convertible_v<T, int>;
}
