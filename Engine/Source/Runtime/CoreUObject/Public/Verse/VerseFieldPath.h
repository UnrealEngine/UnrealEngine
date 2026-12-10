// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

// The path comes from FProperty metadata the Verse class generator records, which cooked builds don't have. Without metadata the
// only path left is the property owner's, which is wrong for interface fields, so the API doesn't exist there.
#if WITH_METADATA

#include "Containers/VersePath.h"
#include "Verse/VersePathRegistry.h"

class FProperty;

namespace UE::VersePathRegistry
{
	/**
	 * Returns the Verse path of the definition that declares the field Property stores, or an invalid path if Property doesn't
	 * store a Verse field with a Verse path registry entry. Fields of parametric and function-local types have none.
	 *
	 * Use this rather than appending the field name to the property owner's Verse path: the class generator creates an interface
	 * field's property on the super-most class that implements the interface, so the owner isn't the type that declares the field.
	 */
	[[nodiscard]] COREUOBJECT_API UE::Core::FVersePath GetFieldVersePath(const FProperty& Property);

	/**
	 * Returns the Verse path registry handle of the field Property stores, or FPathHandle::Null if Property doesn't store a Verse
	 * field registered as data. See GetFieldVersePath.
	 */
	[[nodiscard]] COREUOBJECT_API FPathHandle FindFieldPath(const FProperty& Property);
}

#endif // WITH_METADATA
