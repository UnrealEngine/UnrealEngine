// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/DerivedFrom.h"
#include "Concepts/SameAs.h"

namespace UE
{
	/**
	 * Concept which is satisfied if BaseType is an unambiguous public base class of DerivedType.
	 * Unlike UE::CDerivedFrom, this concept is not satisfied if both unqualified types are the same
	 * (X is not strictly derived from X).
	 */
	template <typename DerivedType, typename BaseType>
	concept CStrictlyDerivedFrom =
		!UE::CSameAs<const volatile DerivedType, const volatile BaseType> &&
		UE::CDerivedFrom<DerivedType, BaseType>;
}
