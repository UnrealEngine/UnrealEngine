// Copyright Epic Games, Inc. All Rights Reserved.

#include "AgentSkill.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/AssetData.h"
#include "Interfaces/ITargetPlatform.h"
#include "ToolsetRegistryToolsetHandler.h"
#include "ToolsetRegistryToolset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AgentSkill)

bool UAgentSkill::NeedsLoadForTargetPlatform(const class ITargetPlatform* TargetPlatform) const
{
	// This asset is intended to be used only for cooked editors to allow access to AgentSkills in UEFN.
	return TargetPlatform->RequiresCookedData() && TargetPlatform->GetRuntimePlatformType() == EBuildTargetType::Editor;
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
			FAgentSkillDetails SkillDetails;
			SkillDetails.Instructions = AgentSkill->Instructions;
			for (const auto& Toolset : AgentSkill->Toolsets)
			{
				UClass* ToolsetClass = Toolset.Get();
				FString ToolsetName = UE::ToolsetRegistry::FToolsetLibraryWrapper::GetToolsetClassName(ToolsetClass);
				SkillDetails.Toolsets.Add(ToolsetName);
			}
			Skills.Add(SkillPath, SkillDetails);
		}
	}	
	return Skills;
}