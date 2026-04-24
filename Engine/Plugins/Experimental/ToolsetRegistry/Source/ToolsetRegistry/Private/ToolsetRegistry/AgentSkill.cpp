// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/AgentSkill.h"

#include "AssetToolsModule.h"
#include "Editor.h"
#include "EditorAssetLibrary.h"
#include "Factories/BlueprintFactory.h"
#include "Interfaces/ITargetPlatform.h"
#include "Kismet/KismetSystemLibrary.h"

#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetLibrary.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AgentSkill)

FAgentSkillDetails UAgentSkill::GetDetails() const
{
	FAgentSkillDetails SkillDetails;
	SkillDetails.Instructions = GeneratePrompt(Instructions);
	for (const auto& Toolset : Toolsets)
	{
		UClass* ToolsetClass = Toolset.Get();
		FString ToolsetName =
			UE::ToolsetRegistry::FFunctionLibraryToolset::GetToolsetClassName(ToolsetClass);
		SkillDetails.Toolsets.Add(ToolsetName);
	}
	return SkillDetails;
}

UAgentSkillBestPractices::UAgentSkillBestPractices()
{
	Description = TEXT(
		"Provides best practices for creating, updating, and reviewing skills in Unreal. "
		"They should be applied whenever creating, updating, or reviewing skills in Unreal.");
}

FString UAgentSkillBestPractices::GeneratePrompt_Implementation(const FString& InitialInstructions) const
{
	return InitialInstructions + TEXT(
		"- Skills should focus on providing essential info the LLM doesn't know and can't learn by using tools.\n"
		"- Skills can include conceptual explanations or step by step instructions or a mix of both.\n"
		"- Skills should be written like a brief to a colleague, not like a program written in natural language.\n"
		"- Skills should generally avoid embedding details like property and tool names as they can change over time.\n"
		"- Skills should be infrastructure-agnostic and avoid referencing orchestration, roles, model names, etc.\n"
		"- Shorter skills are more context efficient, so remove information that isn't essential or evergreen.\n");
}

TMap<FString, FString> UAgentSkillToolset::ListSkills()
{
	TMap<FString, FString> Summaries;
	TArray<FSoftClassPath> DerivedClasses = UToolsetLibrary::GetDerivedClasses(UAgentSkill::StaticClass());
	for (const auto& DerivedClass : DerivedClasses)
	{
		UClass* AgentSkillClass = DerivedClass.TryLoadClass<UAgentSkill>();
		if (!AgentSkillClass)
		{
			UE_LOGF(LogToolsetRegistry, Warning,
				"Unable to load agent skill: %ls", *DerivedClass.ToString());
			continue;
		}
		UAgentSkill* AgentSkill = Cast<UAgentSkill>(AgentSkillClass->GetDefaultObject());
		if (AgentSkill && !AgentSkill->Description.IsEmpty())
		{
			Summaries.Add(AgentSkillClass->GetPathName(), AgentSkill->Description);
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

FString UAgentSkillToolset::CreateSkill(
	const FString& FolderPath, const FString& AssetName, const FString& Description,
	const FAgentSkillDetails& Details)
{
	if (AssetName.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString(TEXT("Cannot create a skill with no name.")));
		return FString();
	}

	if (FolderPath.IsEmpty() || FolderPath[0] != '/')
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("%s is not a valid folder path."), *FolderPath));
		return FString();
	}
	
	UBlueprintFactory* BlueprintFactory = NewObject<UBlueprintFactory>();
	BlueprintFactory->ParentClass = UAgentSkill::StaticClass();

	IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();
	UBlueprint* SkillBlueprint = Cast<UBlueprint>(AssetTools.CreateAsset(
		AssetName, FolderPath, UBlueprint::StaticClass(), BlueprintFactory));

	if (!SkillBlueprint)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Unable to create AgentSkill Blueprint %s in %s."),
				*AssetName, *FolderPath));
		return FString();
	}

	UClass* AgentSkillClass = SkillBlueprint->GeneratedClass;
	FString AgentClassPath = AgentSkillClass->GetPathName();
	if (!UpdateSkill(AgentClassPath, Description, Details))
	{
		UEditorAssetLibrary::DeleteLoadedAssets({ SkillBlueprint });
		// No need for an error as it will be populated by UpdateSkill.
		return FString();
	}

	return AgentClassPath;
}

bool UAgentSkillToolset::UpdateSkill(
	const FString& SkillPath, const FString& Description, const FAgentSkillDetails& Details)
{
	UClass* AgentSkillClass = LoadObject<UClass>(nullptr, SkillPath);
	if (!AgentSkillClass)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("%s is not an AgentSkill asset."), *SkillPath));
		return false;
	}

	UAgentSkill* AgentSkill = Cast<UAgentSkill>(AgentSkillClass->GetDefaultObject());
	if (!AgentSkill)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("%s is not an AgentSkill asset."), *SkillPath));
		return false;
	}

	check(GEditor);
	UToolsetRegistrySubsystem* ToolsetRegistrySubsystem =
		GEditor->GetEditorSubsystem<UToolsetRegistrySubsystem>();
	check(ToolsetRegistrySubsystem);
	TArray<TSoftClassPtr<UToolsetDefinition>> ToolsetClasses;
	for (const auto& ToolsetName : Details.Toolsets)
	{
		TSharedPtr<UE::ToolsetRegistry::FToolset> Toolset =
			ToolsetRegistrySubsystem->ToolsetRegistry.Find(ToolsetName);
		if (!Toolset || !Toolset->GetToolsetClass())
		{
			UKismetSystemLibrary::RaiseScriptError(
				FString::Printf(TEXT("%s is not a valid toolset name."), *ToolsetName));
			return false;
		}
		ToolsetClasses.Add(Toolset->GetToolsetClass());
	}

	AgentSkill->Description = Description;
	AgentSkill->Instructions = Details.Instructions;
	AgentSkill->Toolsets = ToolsetClasses;
	AgentSkill->Modify();
	AgentSkillClass->GetPackage()->MarkPackageDirty();
	return true;
}
