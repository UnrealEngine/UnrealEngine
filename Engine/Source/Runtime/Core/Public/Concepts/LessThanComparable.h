// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/Models.h"

/**
 * Describes a type comparable with another type via the "less than" operator.
 */
struct CLessThanComparableWith {
	template <typename T, typename U>
	auto Requires(bool& Result, const T& A, const U& B) -> decltype(
		Result = A < B,
		Result = B < A
	);
};

/**
 * Describes a type comparable with itself via the "less than" operator.
 */
struct CLessThanComparable {
	template <typename T>
	auto Requires() -> decltype(
		Refines<CLessThanComparableWith, T, T>()
	);
};
