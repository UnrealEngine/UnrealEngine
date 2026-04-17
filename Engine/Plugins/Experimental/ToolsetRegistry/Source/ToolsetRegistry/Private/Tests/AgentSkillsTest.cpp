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
	FString SkillPath;
	FString DefaultDescription = FString(TEXT("Testy test"));
	FString DefaultInstructions = FString(TEXT("Do important testy things."));
	UAgentSkill* AgentSkill;
	UAgentSkill* PromptSkill;
END_DEFINE_SPEC(FAgentSkillSpec)

void FAgentSkillSpec::Define()
{
	BeforeEach([this]()
	{
		MountPoint = "/Automation/";
		FPackageName::RegisterMountPoint(*MountPoint, FPaths::AutomationTransientDir());

		FAgentSkillDetails Details;
		Details.Instructions = DefaultInstructions;
		Details.Toolsets.Add(
			UE::ToolsetRegistry::FBlueprintLibraryToolset::GetToolsetClassName(
				UAgentSkillToolset::StaticClass()));
		SkillPath = UAgentSkillToolset::CreateSkill(
			MountPoint, FString(TEXT("Test")), DefaultDescription, Details);

		UClass* AgentSkillClass = LoadObject<UClass>(nullptr, SkillPath);
		AgentSkill = Cast<UAgentSkill>(AgentSkillClass->GetDefaultObject());

		PromptSkill = Cast<UAgentSkill>(
			UAgentSkillCustomPrompt::StaticClass()->GetDefaultObject());
		PromptSkill->Description = FString(TEXT("CustomPrompt:"));
	});

	AfterEach([this]()
	{
		PromptSkill->Description.Empty();
		PromptSkill = nullptr;
		AgentSkill = nullptr;
		SkillPath.Empty();
		GEngine->ForceGarbageCollection(true);
		UEditorAssetLibrary::DeleteAsset(FString::Printf(TEXT("%sTest"), *MountPoint));
		FPackageName::UnRegisterMountPoint(*MountPoint, FPaths::AutomationTransientDir());
		MountPoint.Empty();
	});

	It("Can create skills", [this]()
	{
		TestEqual(
			"Created", AgentSkill->Description, DefaultDescription);
		TestEqual(
			"Created", AgentSkill->Instructions, DefaultInstructions);
		TestEqual(
			"Created", AgentSkill->Toolsets,
			TArray<TSoftClassPtr<UToolsetDefinition>>({ UAgentSkillToolset::StaticClass() }));
	});

	It("Won't create when given bad folder paths", [this]()
	{
		FAgentSkillDetails Details;
		TestEqual("BadPath", UAgentSkillToolset::CreateSkill(
			FString(), FString(), FString(), Details), FString());
	});

	It("Won't create when given bad asset paths", [this]()
	{
		FAgentSkillDetails Details;
		TestEqual("BadPath", UAgentSkillToolset::CreateSkill(
			MountPoint, FString(), FString(), Details), FString());
	});

	It("Won't create when given non-existant folders", [this]()
	{
		FAgentSkillDetails Details;
		TestEqual("BadPath", UAgentSkillToolset::CreateSkill(
			FString(TEXT("/Bad/Path")), FString(TEXT("Bad")), FString(), Details), FString());
	});

	It("Can update skills", [this]()
	{
		FAgentSkillDetails Details;
		Details.Instructions = FString(TEXT("Foo bar"));
		UAgentSkillToolset::UpdateSkill(SkillPath, FString(TEXT("Bish bosh")), Details);
		TestEqual(
			"Created", AgentSkill->Description, FString(TEXT("Bish bosh")));
		TestEqual(
			"Created", AgentSkill->Instructions, FString(TEXT("Foo bar")));
		TestEqual(
			"Created", AgentSkill->Toolsets,
			TArray<TSoftClassPtr<UToolsetDefinition>>({}));
	});

	It("Won't update when class does not exist", [this]()
	{
		FAgentSkillDetails Details;
		TestFalse("BadPath", UAgentSkillToolset::UpdateSkill(
			FString(TEXT("Does/Not/Exist_C")), FString(), Details));
	});

	It("Won't update when class is not a skill", [this]()
	{
		FAgentSkillDetails Details;
		TestFalse("BadPath", UAgentSkillToolset::UpdateSkill(
			FString(TEXT("/Script/Engine.StaticMeshActor")), FString(), Details));
	});

	It("Won't update when given bad tools", [this]()
	{
		FAgentSkillDetails Details;
		Details.Toolsets.Add(FString(TEXT("Does/Not/Exist_C")));
		TestFalse("BadPath", UAgentSkillToolset::UpdateSkill(
			SkillPath, FString(), Details));
		TestEqual(
			"Created", AgentSkill->Description, DefaultDescription);
		TestEqual(
			"Created", AgentSkill->Instructions, DefaultInstructions);
		TestEqual(
			"Created", AgentSkill->Toolsets,
			TArray<TSoftClassPtr<UToolsetDefinition>>({ UAgentSkillToolset::StaticClass() }));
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
