// Copyright Epic Games, Inc. All Rights Reserved.

#include "AgentSkill.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryHelpers.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Interfaces/ITargetPlatform.h"

#include "ToolsetRegistry/BlueprintLibraryToolset.h"
#include "ToolsetRegistryModule.h"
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

	TSet<FTopLevelAssetPath> DerivedNames;
	AssetRegistry.GetDerivedClassNames({ UAgentSkill::StaticClass()->GetClassPathName() }, {}, DerivedNames);

	TMap<FString, FString> Summaries;
	for (const FTopLevelAssetPath& DerivedName : DerivedNames)
	{
		// We ignore skeleton classes (contained in BPs) but consider all other AgentSkill subclasses.
		if (!DerivedName.GetAssetName().ToString().StartsWith(TEXT("SKEL_")))
		{
			FString PathName = DerivedName.ToString();
			UClass* LoadedClass = FSoftClassPath(PathName).TryLoadClass<UAgentSkill>();
			if (LoadedClass)
			{
				UAgentSkill* AgentSkill = Cast<UAgentSkill>(LoadedClass->GetDefaultObject());
				if (AgentSkill && !AgentSkill->Description.IsEmpty())
				{
					Summaries.Add(PathName, AgentSkill->Description);
				}
			}
			else
			{
				UE_LOG(LogToolsetRegistry, Warning,
					   TEXT("Unable to load AgentSkill subclass: %s"), *DerivedName.ToString());
			}
		}
	}

	return Summaries;
}

TMap<FString, FAgentSkillDetails> UAgentSkillToolset::GetSkills(const TArray<FString>& SkillPaths)
{
	TMap<FString, FAgentSkillDetails> Skills;
	for (const auto& SkillPath : SkillPaths)
	{
		UClass* AgentSkillClass = LoadObject<UClass>(nullptr, SkillPath);
		if (AgentSkillClass)
		{
			UAgentSkill* AgentSkill = Cast<UAgentSkill>(AgentSkillClass->GetDefaultObject());
			if (AgentSkill)
			{
				Skills.Add(SkillPath, AgentSkill->GetDetails());
			}
		}
	}	
	return Skills;
}
