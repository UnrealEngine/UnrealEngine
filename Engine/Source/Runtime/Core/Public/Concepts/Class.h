// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <type_traits>

namespace UE
{
	/**
	 * Concept which is satisfied if T is a class type.
	 */
	template <typename T>
	concept CClass = std::is_class_v<T>;
}
