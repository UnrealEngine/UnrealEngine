// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/CompleteType.h"
#include <type_traits>

namespace UE::Private::MoveConstructible
{
	// PS4 toolchain wrongly reports `FImmovable&` as not move-constructible.
	// `FImmovable&` is move constructible, even if `FImmovable` is not.
	// std::is_reference_v is a workaround for that, which should be safe on all compilers.
	template <typename T, typename QualifiedT>
	concept CMoveConstructibleImpl =
		std::is_reference_v<QualifiedT> ||
		std::is_move_constructible_v<T>;
}

namespace UE
{
	/**
	 * Concept which describes a type which is move-constructible.
	 */
	template <typename T>
	concept CMoveConstructible =
		UE::CCompleteType<T> &&
		UE::Private::MoveConstructible::CMoveConstructibleImpl<T, const volatile T>;
}
