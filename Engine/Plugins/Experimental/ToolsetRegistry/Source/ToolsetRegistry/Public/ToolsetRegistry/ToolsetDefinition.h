// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"

#include "ToolsetDefinition.generated.h"

#define UE_API TOOLSETREGISTRY_API

// This is the common base class for Toolsets defined as UObjects.
// UFunctions that define tools in this class should be static functions and be marked with
//   meta = (AICallable) or meta = (AIRuntimeCallable). AIRuntimeCallable implies AICallable
//   and additionally marks the tool as safe to dispatch from a cooked/runtime build.
// UFunctions which should be ignored by tools should be marked with meta = (AIIgnore)
//   in order to silence errors about invalid UFunctions
UCLASS(BlueprintType, Abstract, MinimalAPI)
class UToolsetDefinition : public UObject
{
	GENERATED_BODY()

public:

	// Note that this virtual method is currently called on the class default object.
	virtual FString GetToolsetVersion() const
	{
		return FString(TEXT("1.0"));
	}

#if WITH_EDITOR
	// Returns an Error if the function cannot be added to the tool and lacks the AIIgnore metadata.
	// Otherwise, returns a Value of whether or not the function can be added to the tool.
	// AIRuntimeCallable implies AICallable for this check.
	UE_API static TValueOrError<bool, FString> IsFunctionAICallable(const TObjectPtr<const UFunction>& Function);

	// Whether the function is tagged AIRuntimeCallable (safe to register and dispatch in
	// cooked builds). Callers should only invoke this on functions that already passed
	// IsFunctionAICallable.
	UE_API static bool IsFunctionAIRuntimeCallable(const TObjectPtr<const UFunction>& Function);
#endif
};
#undef UE_API
