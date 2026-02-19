// Copyright Epic Games, Inc. All Rights Reserved.

#include "AgentSkillsTest.h"
#include "CoreMinimal.h"

#include "Misc/AutomationTest.h"

#include "AgentSkill.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "ObjectTools.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "Tests/AgentSkillsTest.h"
#include "Tests/ToolsetRegistryTestFlags.h"
#include "ToolsetRegistry/BlueprintLibraryToolset.h"


#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FAgentSkillSpec, "AI.ToolsetRegistry.AgentSkillSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)	
	FString MountPoint;
	FString PackagePath;
	UAgentSkill* AgentSkill;
END_DEFINE_SPEC(FAgentSkillSpec)

void FAgentSkillSpec::Define()
{
	BeforeEach([this]()
	{
		MountPoint = "/Automation/";		
		FPackageName::RegisterMountPoint(*MountPoint, FPaths::AutomationTransientDir());

		PackagePath = MountPoint + TEXT("TestSkill");
		UPackage* Package = CreatePackage(*PackagePath);
		AgentSkill = NewObject<UAgentSkill>(Package, TEXT("TestSkill"), RF_Public | RF_Standalone);
		AgentSkill->Description = "Testy test";
		AgentSkill->Toolsets.Add(UAgentSkillToolset::StaticClass());
		AgentSkill->Instructions = "Do important testy things.";
		Package->MarkPackageDirty();

		TArray<UPackage*> PackagesToSave;
		PackagesToSave.Add(Package);
		FEditorFileUtils::PromptForCheckoutAndSave(PackagesToSave, false, false);
	});

	AfterEach([this]()
	{
		FPackageName::UnRegisterMountPoint(*MountPoint, FPaths::AutomationTransientDir());
		MountPoint.Empty();
		PackagePath.Empty();
		AgentSkill = nullptr;
	});


	It("List skill summaries", [this]()
	{		
		TMap<FString, FString> Skills = UAgentSkillToolset::ListSkills();
		FString* Description = Skills.Find(PackagePath);
		TestTrue("Summary", Description != nullptr);
		if (Description)
		{
			TestEqual("Summary", *Description, AgentSkill->Description);
		}
	});

	It("Get skill details", [this]()
	{
		TMap<FString, FAgentSkillDetails> Summaries =
			UAgentSkillToolset::GetSkills(TArray<FString>({ PackagePath }));
		FAgentSkillDetails* Details = Summaries.Find(PackagePath);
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
