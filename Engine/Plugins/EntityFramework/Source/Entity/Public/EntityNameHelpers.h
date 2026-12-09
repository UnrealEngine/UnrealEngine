// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace verse
{
	class entity;
}

// Note: These functions are highly specialized for the current MakeUniversallyUniqueObjectName
// implementation. If its algorithm or format changes, these need to be updated as well.
namespace UE::EntityNameHelpers
{

struct FUniversallyUniqueObjectNameResult
{
	//! Plain name string of the passed FName.
	FString PlainName;
	//! The index at which the suffix was found in the plain name.
	int32 SuffixIndex;
};

/**
 * Checks that an entity name is a legal Verse identifier. Accepts either an entity's full name or just the part a user edits.
 * A Verse-mangled name is checked by its Verse name.
 * Also used for prefab names: a prefab is an entity class, and follows the same rules.
 * Always passes when Verse.EnforceIdentifierNames is off.
 * @param	Name				Entity or prefab name, with or without an entity's universally unique suffix
 * @param	OutErrorMessage		Optional error message
 * @returns	True if Name can be used as an entity or prefab name
 */
ENTITY_API bool IsValidEntityName(FStringView Name, FText* OutErrorMessage = nullptr);

/**
 * Makes a legal entity name from Name, for names the user did not type (class or asset names, pasted text), before a
 * universally unique suffix is added. A legal name is returned as is without allocating, so this can
 * be used on hot creation paths. Also used for suggested prefab names.
 * If nothing legal remains, returns "Entity". Returns Name unchanged when Verse.EnforceIdentifierNames is off.
 */
ENTITY_API FName MakeValidEntityName(FName Name);

/**
 * Generates an entity name with a unique duplicate suffix for its scope Outer if duplicates are present.
 * BaseName is first made a legal entity name, as by MakeValidEntityName.
 * Generated entity name will have first free duplicate suffix chronologically after any duplicate suffix contained in BaseName
 * @param	ParentEntity			Parent entity of entity for which name is being generated
 * @param	BaseName				Base name to use when generating the globally unique object name, may or may not have duplicate suffix
 * @param	DuplicateSuffixesMap	[optional] Map from Outers to map of BaseNames to sets of used duplicate suffixes
 * @returns	Generated FName made from given BaseName and unique duplicate suffix if duplicates are present
 */
ENTITY_API FName MakeIncrementedEntityName(const verse::entity* ParentEntity, const FString& BaseName, TMap<const verse::entity*, TMap<FString, TSet<int32>>>* DuplicateSuffixesMap = nullptr);

/**
 * Removes GUID from entity names
 * @param	FullName	Name of Entity including GUID
 * @returns	stripped version of FullName without GUID
 */
ENTITY_API FName GetEntityNameWithoutGuid(FName FullName);

/**
 * Checks if the passed name has a valid Universally Unique Object Name suffix.
 * @param	Name		The name to check.
 * @param	OutResult	[optional] String data at which the Universally Unique Object Name suffix was found.
 * @returns	True if the name is a valid Universally Unique Object Name, otherwise false.
 */
ENTITY_API bool IsUniversallyUniqueObjectName(const FName& Name, FUniversallyUniqueObjectNameResult* OutResult = nullptr);
/**
 * Parses the passed name for valid Universally Unique Object Name data.
 * @param	Name		The name to parse.
 * @param	OutResult	[optional] String data at which the Universally Unique Object Name suffix was found.
 * @returns	The parsed UUID and FName number if successful, otherwise an unset optional.
 */
ENTITY_API TOptional<TPair<uint64, int32>> ParseUniversallyUniqueObjectName(const FName& Name, FUniversallyUniqueObjectNameResult* OutResult = nullptr);

}
