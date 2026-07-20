// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "ToolsetRegistry/ToolAccessMode.h"

#include "ToolsetRegistryManifest.generated.h"

USTRUCT()
struct FToolsetToolManifestEntry
{
	GENERATED_BODY()

	// NAME_None when the tool has no world-context parameter.
	UPROPERTY(VisibleAnywhere, Category = "Toolset Registry Manifest")
	FName WorldContextParamName;

	// Per-function JSON schema (the {name, description, inputSchema, outputSchema} object).
	UPROPERTY(VisibleAnywhere, Category = "Toolset Registry Manifest")
	FString JsonSchema;

	// Parameter names whose C++ default is null/None/empty. Dispatch lets the agent pass
	// null for these without raising a converter error.
	UPROPERTY(VisibleAnywhere, Category = "Toolset Registry Manifest")
	TSet<FName> NullableParams;

	// True when the source function carries meta=(AIRuntimeCallable). Tools without this
	// flag are editor-only and must not be registered when loading the manifest at cooked
	// runtime.
	UPROPERTY(VisibleAnywhere, Category = "Toolset Registry Manifest")
	bool bRuntimeCallable = false;

	// Authority the tool exercises, from meta=(AIAccessMode=...).
	UPROPERTY(VisibleAnywhere, Category = "Toolset Registry Manifest")
	EToolAccessMode AccessMode = EToolAccessMode::Execute;
};

USTRUCT()
struct FToolsetManifestEntry
{
	GENERATED_BODY()

	// The native UToolsetDefinition subclass this toolset wraps. Used at runtime to resolve
	// the CDO for ProcessEvent and to look up UFunctions via FindFunctionByName.
	UPROPERTY(VisibleAnywhere, Category = "Toolset Registry Manifest")
	FSoftClassPath ToolsetClass;

	UPROPERTY(VisibleAnywhere, Category = "Toolset Registry Manifest")
	FString Description;

	// Toolset-level schema text (what the agent sees as the catalog entry for this toolset).
	UPROPERTY(VisibleAnywhere, Category = "Toolset Registry Manifest")
	FString JsonSchema;

	// Keyed by UFunction name.
	UPROPERTY(VisibleAnywhere, Category = "Toolset Registry Manifest")
	TMap<FName, FToolsetToolManifestEntry> Tools;
};

UCLASS(MinimalAPI)
class UToolsetRegistryManifest : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(VisibleAnywhere, Category = "Toolset Registry Manifest")
	FName PluginName;

	// Keyed by FToolset::GetToolsetName.
	UPROPERTY(VisibleAnywhere, Category = "Toolset Registry Manifest")
	TMap<FName, FToolsetManifestEntry> Toolsets;
};

namespace UE::ToolsetRegistry
{
	/// Returns whether ParamName on OwningFunction is allowed to receive null at dispatch.
	bool IsBakedParamNullable(const UFunction* OwningFunction, FName ParamName);
}
