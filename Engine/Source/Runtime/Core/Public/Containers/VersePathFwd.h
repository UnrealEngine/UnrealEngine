// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	VersePath.h: Forward declarations of VersePath-related types
=============================================================================*/

#pragma once

#include "CoreTypes.h"
#include "Containers/StringFwd.h"

class FArchive;
class FString;
class FText;

namespace UE::Core
{
	struct FVersePath;

	[[nodiscard]] bool operator==(const FVersePath& Lhs, const FVersePath& Rhs);
	[[nodiscard]] bool operator!=(const FVersePath& Lhs, const FVersePath& Rhs);

	FArchive& operator<<(FArchive& Ar, FVersePath& VersePath);

	[[nodiscard]] CORE_API uint32 GetTypeHash(const UE::Core::FVersePath& VersePath);

	/**
	 * Checks that Ident is a legal Verse identifier: non-empty, starting with an ASCII letter or underscore,
	 * followed only by ASCII letters, digits or underscores, and not the reserved lone underscore "_".
	 * Reserved words are not checked currently; their set depends on the Verse version and lives in the compiler.
	 * @param Ident					The identifier to check.
	 * @param OutErrorMessage		[optional] Cleared on success; set to a user-facing reason on failure.
	 * @param IdentTermReplacement	[optional] Replaces "Verse identifier" in the error message, e.g. "Entity name".
	 * @return True if Ident is a legal Verse identifier.
	 */
	[[nodiscard]] CORE_API bool IsValidVerseIdentifier(FStringView Ident, FText* OutErrorMessage = nullptr, const FText* IdentTermReplacement = nullptr);

	/**
	 * Whether names of content that becomes Verse code (entities, prefabs) and names chosen for assets by scripts must be
	 * legal Verse identifiers, and generated names are made legal. Controlled by the console variable
	 * Verse.EnforceIdentifierNames, on by default, so the rules can be turned off without a new build.
	 * IsValidVerseIdentifier and MakeValidVerseIdentifier themselves are not affected by it.
	 */
	[[nodiscard]] CORE_API bool ShouldEnforceVerseIdentifierNames();

	/**
	 * Makes a legal Verse identifier from Str by dropping illegal characters, collapsing whitespace runs into
	 * underscores and prefixing a leading digit with an underscore. A Str that is already a legal identifier is
	 * returned unchanged. When nothing legal remains, or only the reserved "_", returns Fallback.
	 * @param Str		The string to make an identifier from.
	 * @param Fallback	Returned when nothing legal remains; must itself be a legal Verse identifier.
	 */
	[[nodiscard]] CORE_API FString MakeValidVerseIdentifier(FStringView Str, const TCHAR* Fallback = TEXT("_0"));
}
