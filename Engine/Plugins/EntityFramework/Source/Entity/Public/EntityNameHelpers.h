// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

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
