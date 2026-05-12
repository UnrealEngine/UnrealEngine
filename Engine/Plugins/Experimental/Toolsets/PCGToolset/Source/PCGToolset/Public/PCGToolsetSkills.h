// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "PCGToolset.h"
#include "PCGToolsetLibraryCore.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Interfaces/IPluginManager.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/FileHelper.h"
#include "ToolsetRegistry/AgentSkill.h"
#include "ToolsetRegistry/ToolsetRegistry.h"

#include "PCGToolsetSkills.generated.h"

UCLASS()
class UPCGGraphGenerationSkill : public UAgentSkill
{
	GENERATED_BODY()

protected:
	virtual FString GeneratePrompt_Implementation(const FString& InitialInstructions) const override
	{
		FString CustomInstructions = InitialInstructions;
		CustomInstructions.ReplaceInline(TEXT("{Subgraphs}"),
			*JoinPathsWithDescriptions(UPCGToolset::ListAvailableSubgraphs()));
		CustomInstructions.ReplaceInline(TEXT("{Nodes}"), *FString::Join(UPCGToolset::ListNativeNodes(true), TEXT(", ")));
		CustomInstructions.ReplaceInline(TEXT("{Examples}"),
			*JoinPathsWithDescriptions(PCGToolsetLibrary::Graph::FindGraphPaths(
				PCGToolsetLibrary::Constants::GetExamplesDirectories())));
		CustomInstructions.ReplaceInline(TEXT("{Instant Graphs}"),
			*JoinPathsWithDescriptions(PCGToolsetLibrary::Graph::FindGraphPaths(
				PCGToolsetLibrary::Constants::GetInstantGraphDirectories())));
		return CustomInstructions;
	}

private:
	/** Joins graph paths as "<path> - <description>" lines. Missing or empty
	  * descriptions render as "<no description>". 
	  */
	static FString JoinPathsWithDescriptions(const TArray<FString>& GraphPaths)
	{
		const IAssetRegistry& Registry =
			FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
		TArray<FString> Lines;
		Lines.Reserve(GraphPaths.Num());
		for (const FString& Path : GraphPaths)
		{
			const FAssetData Data = Registry.GetAssetByObjectPath(FSoftObjectPath(Path));
			const FString Description = Data.GetTagValueRef<FText>(
				GET_MEMBER_NAME_CHECKED(UPCGGraph, Description)).ToString();
			Lines.Add(FString::Printf(TEXT("%s - %s"),
				*Path,
				Description.IsEmpty() ? TEXT("<no description>") : *Description));
		}
		return FString::Join(Lines, LINE_TERMINATOR);
	}
};
