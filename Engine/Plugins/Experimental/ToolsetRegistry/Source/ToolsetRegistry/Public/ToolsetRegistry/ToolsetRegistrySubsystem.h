// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"
#include "UObject/ObjectPtr.h"

#include "ToolsetRegistry.h"

#include "ToolsetRegistrySubsystem.generated.h"

#define UE_API TOOLSETREGISTRY_API

class FSubsystemCollectionBase;

UCLASS(BlueprintType, MinimalAPI)
class UToolsetRegistrySubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	// Get the toolset registry subsystem.  Optionally log a warning if passed a non-empty string
	// (the warning message will start with the passed-in string).
	UE_API static TValueOrError<TObjectPtr<UToolsetRegistrySubsystem>, FString> Get(
		const FString& WarningMessage = FString());
	
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// The set of registered toolset handlers.
	UE::ToolsetRegistry::FToolsetRegistry ToolsetRegistry;
};

#undef UE_API
