// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/Class.h"
#include "Concepts/CompleteType.h"
#include "Concepts/SameAs.h"
#include <type_traits>

namespace UE
{
	/**
	 * Concept which is satisfied if BaseType is an unambiguous public base class of DerivedType or is of the same unqualified type.
	 *
	 * We use this instead of std::derived_from because <concepts> isn't a well supported header yet.
	 */
	template <typename DerivedType, typename BaseType>
	concept CDerivedFrom =
		// Only classes can be derived from one another
		UE::CClass<DerivedType> &&
		UE::CClass<BaseType> &&
		(
			// Check if the types are the same unqualified type and are class types - if so, we can skip the completeness checks
			UE::CSameAs<const volatile DerivedType, const volatile BaseType> ||
			(
				UE::CCompleteType<DerivedType> &&
				// The completeness test for the base type is deliberately skipped.  By definition, a complete derived type cannot inherit an incomplete base type.
				// UE::CCompleteType<BaseType> &&
				std::is_base_of_v<BaseType, DerivedType> &&
				std::is_convertible_v<const volatile DerivedType*, const volatile BaseType*>
			)
		);
}
