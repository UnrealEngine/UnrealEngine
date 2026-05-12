// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Engine/DeveloperSettings.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"
#include "UObject/ObjectPtr.h"

#include "ToolsetRegistry.h"

#include "ToolsetRegistrySubsystem.generated.h"

#define UE_API TOOLSETREGISTRY_API

class FSubsystemCollectionBase;

UCLASS(config=EditorPerProjectUserSettings, defaultconfig, MinimalAPI, meta=(DisplayName="Toolset Registry"))
class UToolsetRegistrySettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	// Toolsets and tools whose names match any of these patterns are hidden. Patterns
	// enclosed in forward slashes (e.g., /^Fake.*/) are treated as regular expressions;
	// all others are matched as case-insensitive substrings. Block takes precedence over
	// AllowedNames.
	UPROPERTY(config, EditAnywhere, Category="Toolset Registry")
	TArray<FString> BlockedNames;

	// When non-empty, only toolsets and tools whose names match one of these patterns are
	// visible. Same pattern syntax as BlockedNames. Block takes precedence over this list.
	UPROPERTY(config, EditAnywhere, Category="Toolset Registry")
	TArray<FString> AllowedNames;
};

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
