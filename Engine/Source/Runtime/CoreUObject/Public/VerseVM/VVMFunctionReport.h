// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "HAL/Platform.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

namespace Verse
{
struct FStructuredArchiveVisitor;

struct FReportedFunction
{
	FName Name;
	FName Qualifier;
	uint64 NumCalls = 0;

	FORCEINLINE void CountCall()
	{
		++NumCalls;
	}
};

struct AUTORTFM_DISABLE FReportedFunctions
{
	static COREUOBJECT_API FReportedFunction& FindOrAdd(FName Name, FName Qualifier);

	// Calls Visitor for every function called since the last harvest, then resets it.
	static COREUOBJECT_API void Harvest(TFunctionRef<void(FName Name, FName Qualifier, uint64 NumCalls)> Visitor);

	static COREUOBJECT_API void ResetNumCalls();

	// Saves a procedure's report key; on load, links the procedure to its entry.
	static COREUOBJECT_API void Serialize(FStructuredArchiveVisitor& Visitor, FReportedFunction*& Function);
};
} // namespace Verse

#endif // WITH_VERSE_VM
