// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"
#include "UObject/ScriptInterface.h"

#include "ToolsetRegistry/ToolAccessMode.h"
#include "ToolsetRegistry/ToolsetPermissionProvider.h"

#include "ToolsetDefinition.generated.h"

#define UE_API TOOLSETREGISTRY_API

// This is the common base class for Toolsets defined as UObjects.
// UFunctions that define tools in this class should be static functions and be marked with
//   meta = (AICallable) or meta = (AIRuntimeCallable). AIRuntimeCallable implies AICallable
//   and additionally marks the tool as safe to dispatch from a cooked/runtime build.
// A tool may declare how much authority it exercises with
//   meta = (AIAccessMode = "Read"|"Write"|"Execute"). This is emitted in the tool's schema as
//   annotations.accessMode so hosts can decide whether a call needs confirmation. Tools that
//   declare no mode default to "Execute" (could do just about anything).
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

	// Bare tool names (UFUNCTION names) to hide from the agent right now, given one registered
	// permission provider. Default: none. Called once per provider registered with
	// FToolsetRegistry; overrides that don't care about permissions can ignore the parameter.
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category = "Toolset", meta = (AIIgnore))
	UE_API TArray<FName> GetToolsToHide(const TScriptInterface<IToolsetPermissionProvider>& Provider) const;
	virtual TArray<FName> GetToolsToHide_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
	{
		return {};
	}

	// Whether to hide the whole toolset from the agent for the given permission provider. Default: false.
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category = "Toolset", meta = (AIIgnore))
	UE_API bool IsToolsetHidden(const TScriptInterface<IToolsetPermissionProvider>& Provider) const;
	virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
	{
		return false;
	}

#if WITH_METADATA
	// Returns an Error if the function cannot be added to the tool and lacks the AIIgnore metadata.
	// Otherwise, returns a Value of whether or not the function can be added to the tool.
	// AIRuntimeCallable implies AICallable for this check.
	UE_API static TValueOrError<bool, FString> IsFunctionAICallable(const TObjectPtr<const UFunction>& Function);

	// Whether the function is tagged AIRuntimeCallable (safe to register and dispatch in
	// cooked builds). Callers should only invoke this on functions that already passed
	// IsFunctionAICallable.
	UE_API static bool IsFunctionAIRuntimeCallable(const TObjectPtr<const UFunction>& Function);

	// Returns the access mode declared by meta=(AIAccessMode="Read"|"Write"|"Execute").
	// Defaults to EToolAccessMode::Execute when the function declares no mode or declares an
	// unrecognized value (in the latter case a warning is logged). Callers should only invoke
	// this on functions that already passed IsFunctionAICallable.
	UE_API static EToolAccessMode GetFunctionAccessMode(const TObjectPtr<const UFunction>& Function);
#endif
};
#undef UE_API
