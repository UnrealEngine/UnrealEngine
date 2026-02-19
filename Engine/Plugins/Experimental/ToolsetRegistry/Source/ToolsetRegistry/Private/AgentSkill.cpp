// Copyright Epic Games, Inc. All Rights Reserved.

#include "AgentSkill.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/AssetData.h"
#include "Interfaces/ITargetPlatform.h"

#include "ToolsetRegistry/BlueprintLibraryToolset.h"
#include "ToolsetRegistry/Toolset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AgentSkill)

FAgentSkillDetails UAgentSkill::GetDetails() const
{
	FAgentSkillDetails SkillDetails;
	SkillDetails.Instructions = GeneratePrompt(Instructions);
	for (const auto& Toolset : Toolsets)
	{
		UClass* ToolsetClass = Toolset.Get();
		FString ToolsetName =
			UE::ToolsetRegistry::FBlueprintLibraryToolset::GetToolsetClassName(ToolsetClass);
		SkillDetails.Toolsets.Add(ToolsetName);
	}
	return SkillDetails;
}

TMap<FString, FString> UAgentSkillToolset::ListSkills()
{	
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();
		
	FARFilter Filter;
	Filter.ClassPaths.Add(UAgentSkill::StaticClass()->GetClassPathName());
	Filter.bRecursiveClasses = true;
	TArray<FAssetData> AssetDataList;
	AssetRegistry.GetAssets(Filter, AssetDataList);
	
	TMap<FString, FString> Summaries;
	for (const auto& AssetData : AssetDataList)
	{
		UObject* LoadedAsset = AssetData.GetAsset();
		UAgentSkill* AgentSkill = Cast<UAgentSkill>(LoadedAsset);
		if (AgentSkill)
		{
			Summaries.Add(AssetData.PackageName.ToString(), AgentSkill->Description);
		}
	}
	return Summaries;
}

TMap<FString, FAgentSkillDetails> UAgentSkillToolset::GetSkills(const TArray<FString>& SkillPaths)
{	
	TMap<FString, FAgentSkillDetails> Skills;
	for (const auto& SkillPath : SkillPaths)
	{
		UAgentSkill* AgentSkill = LoadObject<UAgentSkill>(nullptr, SkillPath);
		if (AgentSkill)
		{			
			Skills.Add(SkillPath, AgentSkill->GetDetails());
		}
	}	
	return Skills;
}