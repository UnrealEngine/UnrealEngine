// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NiagaraAIAssistantToolset.h"
#include "StructUtils/InstancedStruct.h"
#include "NiagaraExternalSystemEditorUtilities.h"

#include "ToolsetRegistry/AgentSkill.h"

#include "NiagaraAIAssistantTools_Info.generated.h"

//////////////////////////////////////////////////////////////////////////

/**
 * Asset discovery group defining content directory paths.
 *
 * Groups asset paths by purpose (templates, modules, materials, etc.)
 * with descriptions to guide asset discovery.
 */
USTRUCT(BlueprintType)
struct FNiagaraAIAssistantAssetDiscoveryGroup
{
	GENERATED_BODY()

	/// Description of what types of assets are in these paths and when to use them
	UPROPERTY(EditAnywhere, Category="Asset Group")
	FString Description;

	/// Content directory paths containing assets for this group
	UPROPERTY(EditAnywhere, Category="Asset Group")
	TArray<FString> Paths;
};

/**
 * AI Assistant Toolset for general Niagara information and guidance.
 *
 * Provides:
 * - Enum value lookups
 * - Asset discovery paths
 * - General usage information
 *
 * Call these functions when you need context about Niagara types or asset locations.
 */
UCLASS(Blueprintable)
class UNiagaraAIAssistantToolset_Info : public UNiagaraAIAssistantToolset
{
	GENERATED_BODY()

public:

	/**
	 * Returns information about a UEnum and all its values.
	 * ALWAYS call this when working with a UEnum type to see valid values.
	 */
	UFUNCTION(meta = (AICallable), Category = "")
	static FString UEnum_Info(UEnum* Enum);

	/**
	 * Returns asset discovery paths for Niagara content.
	 * Includes: Systems, Emitters, Modules, Materials, Textures, Meshes, etc.
	 *
	 * ALWAYS call this when searching for Niagara assets to know where to look.
	 */
	UFUNCTION(meta = (AICallable), Category = "Asset Discovery")
	static TArray<FNiagaraAIAssistantAssetDiscoveryGroup> GetAssetDiscoveryInfo();
};



/** Agent skill for assisting with Niagara tasks. */
UCLASS(Blueprintable)
class UAgentSkill_NiagaraBase : public UAgentSkill
{
	GENERATED_BODY()

protected:
	virtual FString GeneratePrompt_Implementation(const FString& InitialInstructions) const override;

	/// Asset discovery groups to include in the skill prompt for asset guidance
	UPROPERTY(EditAnywhere, Category="Assets")
	TArray<FNiagaraAIAssistantAssetDiscoveryGroup> AssetDiscoveryGroups;
};