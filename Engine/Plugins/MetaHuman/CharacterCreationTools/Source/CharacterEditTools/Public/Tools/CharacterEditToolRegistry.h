// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Array.h"
#include "Templates/Casts.h"

// CoreUObject
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/NameTypes.h"

#include "CharacterEditToolRegistry.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class UCharacterEditToolBase;

/**
 * Owns named UCharacterEditToolBase instances and their lifetime (GC keep-alive + ShutdownAll). When placed in
 * a tool manager's context store, lets interactive tools resolve their host tool by ToolName via Find<ToolType>().
 */
UCLASS(MinimalAPI, Transient)
class UCharacterEditToolRegistry : public UObject
{
	GENERATED_BODY()

public:
	/** Registers a tool under its ToolName (must be set). Returns false if the tool is null or unnamed. */
	UE_API bool Register(UCharacterEditToolBase* InTool);

	/** Finds a registered tool by name, or null if none is registered under that name. */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit")
	UE_API UCharacterEditToolBase* Find(FName InName) const;

	/** Finds a registered tool by name and casts it to ToolType, or null. */
	template <typename ToolType>
	ToolType* Find(FName InName) const
	{
		return Cast<ToolType>(Find(InName));
	}

	/** Returns true if a tool is registered under the given name. */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit")
	UE_API bool Contains(FName InName) const;

	/** Returns the names of all registered tools, sorted lexically. */
	UFUNCTION(BlueprintPure, Category = "CharacterEdit")
	UE_API TArray<FName> GetRegisteredToolNames() const;

	/** Detaches every registered tool from its editing session (calls UCharacterEditToolBase::Shutdown on each). */
	UE_API void ShutdownAll();

private:
	UPROPERTY()
	TMap<FName, TObjectPtr<UCharacterEditToolBase>> Tools;
};

#undef UE_API
