// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GraphDsl/DslForm.h"

// Shared compound literal shapes: numeric tuples, structs, and object-reference prefixes.
namespace UE::GraphDsl::Values
{
	// Prefix matching is case-sensitive.
	inline constexpr const TCHAR* ObjPrefix = TEXT("obj:");
	inline constexpr const TCHAR* ClassPrefix = TEXT("class:");
	inline constexpr const TCHAR* SoftPrefix = TEXT("soft:");

	// Strips a recognized object-reference prefix, leaving OutPath unchanged when none is present.
	GRAPHDSL_API bool StripRefPrefix(const FString& Text, FString& OutPath);

	// True for a plain list of at least two numeric literals.
	GRAPHDSL_API bool IsTupleForm(const FDslForm& Form);

	// True for a list headed by the exact symbol 'struct'.
	GRAPHDSL_API bool IsStructForm(const FDslForm& Form);

	// Parses struct field pairs, ignoring an optional informational type tag and resetting OutPairs.
	GRAPHDSL_API bool ParseStructPairs(const FDslForm& Form, TArray<TPair<FString, const FDslForm*>>& OutPairs);
}
