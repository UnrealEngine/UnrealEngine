// Copyright Epic Games, Inc. All Rights Reserved.

#include "AgentSkillsTest.h"

#include "CoreMinimal.h"
#include "EditorAssetLibrary.h"
#include "Engine/Engine.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "Tests/ToolsetRegistryTestFlags.h"
#include "ToolsetRegistry/AgentSkill.h"
#include "ToolsetRegistry/BlueprintLibraryToolset.h"


#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FAgentSkillSpec, "AI.ToolsetRegistry.AgentSkillSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	FString MountPoint;
	FString PackagePath;
	UBlueprint* SkillBlueprint;
	UAgentSkill* AgentSkill;
	UAgentSkill* PromptSkill;
END_DEFINE_SPEC(FAgentSkillSpec)

void FAgentSkillSpec::Define()
{
	BeforeEach([this]()
	{
		MountPoint = "/Automation/";
		FPackageName::RegisterMountPoint(*MountPoint, FPaths::AutomationTransientDir());

		PackagePath = MountPoint + TEXT("TestSkill");
		UPackage* Package = CreatePackage(*PackagePath);
		SkillBlueprint = FKismetEditorUtilities::CreateBlueprint(
			UAgentSkill::StaticClass(), Package, TEXT("TestSkill"), EBlueprintType::BPTYPE_Normal);

		AgentSkill = Cast<UAgentSkill>(SkillBlueprint->GeneratedClass->GetDefaultObject());
		AgentSkill->Description = "Testy test";
		AgentSkill->Toolsets.Add(UAgentSkillToolset::StaticClass());
		AgentSkill->Instructions = "Do important testy things.";
		Package->MarkPackageDirty();

		TArray<UPackage*> PackagesToSave;
		PackagesToSave.Add(Package);
		FEditorFileUtils::PromptForCheckoutAndSave(PackagesToSave, false, false);

		PromptSkill = Cast<UAgentSkill>(UAgentSkillCustomPrompt::StaticClass()->GetDefaultObject());
		PromptSkill->Description = FString("CustomPrompt:");
	});

	AfterEach([this]()
	{
		PromptSkill->Description.Empty();
		PromptSkill = nullptr;
		AgentSkill = nullptr;
		GEngine->ForceGarbageCollection(true);
		UEditorAssetLibrary::DeleteLoadedAssets({ SkillBlueprint });
		SkillBlueprint = nullptr;
		PackagePath.Empty();
		FPackageName::UnRegisterMountPoint(*MountPoint, FPaths::AutomationTransientDir());
		MountPoint.Empty();
	});

	It("List skill summaries", [this]()
	{
		TMap<FString, FString> Skills = UAgentSkillToolset::ListSkills();

		// AgentSkill in a native class
		{
			FString* Description = Skills.Find(PromptSkill->GetClass()->GetPathName());
			TestTrue("Summary", Description != nullptr);
			if (Description)
			{
				TestEqual("Summary", *Description, PromptSkill->Description);
			}
		}
		// AgentSkill in BP class.
		{
			FString* Description = Skills.Find(AgentSkill->GetClass()->GetPathName());
			TestTrue("Summary", Description != nullptr);
			if (Description)
			{
				TestEqual("Summary", *Description, AgentSkill->Description);
			}
		}
	});

	It("Get skill details", [this]()
	{
		FString ClassName = AgentSkill->GetClass()->GetPathName();
		TMap<FString, FAgentSkillDetails> Summaries =
			UAgentSkillToolset::GetSkills(TArray<FString>({ ClassName }));
		FAgentSkillDetails* Details = Summaries.Find(ClassName);
		TestTrue("Details", Details != nullptr);
		if (Details)
		{
			TestEqual("Details", Details->Instructions, AgentSkill->Instructions);
			TestEqual("Details", Details->Toolsets.Num(), AgentSkill->Toolsets.Num());
			TestEqual("Details", Details->Toolsets[0],
				UE::ToolsetRegistry::FBlueprintLibraryToolset::GetToolsetClassName(
					AgentSkill->Toolsets[0].Get()));
		}
	});

	It("Can't load non-existant skills", [this]()
	{
		TMap<FString, FAgentSkillDetails> Summaries =
			UAgentSkillToolset::GetSkills(TArray<FString>({ "DoesNotExist" }));
		TestEqual("Details", Summaries.Num(), 0);
	});

	It("Can customize prompt geneation", [this]()
	{
		TObjectPtr<UAgentSkill> AgentSkillCustom = NewObject<UAgentSkillCustomPrompt>();
		AgentSkillCustom->Instructions = FString(TEXT("FooBar"));
		FAgentSkillDetails Details = AgentSkillCustom->GetDetails();
		TestEqual("Details", Details.Instructions, FString(TEXT("FooBarBishBosh")));
	});
}

#endif
