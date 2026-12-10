// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/CompleteType.h"
#include <type_traits>

namespace UE::Private::Constructible
{
	template <typename T, typename... ArgTypes>
	concept CConstructibleImpl = std::is_constructible_v<T, ArgTypes...>;
}

namespace UE
{
	/**
	 * Concept which describes a type which is constructible from the given argument types.
	 */
	template <typename T, typename... ArgTypes>
	concept CConstructible =
		UE::CCompleteType<T> &&
		UE::Private::Constructible::CConstructibleImpl<const volatile T, ArgTypes...>;
}
