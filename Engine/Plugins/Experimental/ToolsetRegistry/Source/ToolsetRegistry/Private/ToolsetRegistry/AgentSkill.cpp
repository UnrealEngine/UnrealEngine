// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/AgentSkill.h"

#include "AssetRegistry/AssetData.h"
#include "Interfaces/ITargetPlatform.h"

#include "ToolsetRegistry/BlueprintLibraryToolset.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetLibrary.h"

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
	TMap<FString, FString> Summaries;
	TArray<UClass*> DerivedClasses = UToolsetLibrary::GetDerivedClasses(UAgentSkill::StaticClass());
	for (const UClass* DerivedClass : DerivedClasses)
	{
		UAgentSkill* AgentSkill = Cast<UAgentSkill>(DerivedClass->GetDefaultObject());
		if (AgentSkill && !AgentSkill->Description.IsEmpty())
		{
			Summaries.Add(DerivedClass->GetPathName(), AgentSkill->Description);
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
