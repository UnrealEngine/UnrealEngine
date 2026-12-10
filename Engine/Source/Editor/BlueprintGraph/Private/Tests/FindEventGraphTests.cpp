// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace FindEventGraphTestUtils
{
	// An actor Blueprint under a unique transient name, so a rerun in the same session can't collide
	// with an earlier one. CreateBlueprint makes it standalone, so release that for GC on scope exit.
	struct FTempBlueprint
	{
		UBlueprint* Blueprint;

		explicit FTempBlueprint(const TCHAR* Prefix)
			: Blueprint(FKismetEditorUtilities::CreateBlueprint(
				AActor::StaticClass(),
				GetTransientPackage(),
				MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), FName(Prefix)),
				BPTYPE_Normal,
				UBlueprint::StaticClass(),
				UBlueprintGeneratedClass::StaticClass(),
				NAME_None))
		{
		}

		~FTempBlueprint()
		{
			if (Blueprint)
			{
				Blueprint->ClearFlags(RF_Standalone);
			}
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFindEventGraphDefault, "Blueprints.Utils.FindEventGraph.Default", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFindEventGraphDefault::RunTest(const FString& Parameters)
{
	FindEventGraphTestUtils::FTempBlueprint TempBlueprint(TEXT("FindEventGraphDefaultBP"));
	UBlueprint* Blueprint = TempBlueprint.Blueprint;
	if (!TestNotNull(TEXT("Blueprint created"), Blueprint))
	{
		return false;
	}

	UEdGraph* EventGraph = FBlueprintEditorUtils::FindEventGraph(Blueprint);
	TestNotNull(TEXT("Default blueprint has an event graph"), EventGraph);
	if (EventGraph)
	{
		TestEqual(TEXT("It is the graph named EventGraph"), EventGraph->GetFName(), UEdGraphSchema_K2::GN_EventGraph);
	}
	return true;
}

// Mirrors blueprint types such as Gameplay Abilities, whose only ubergraph has a different name
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFindEventGraphRenamed, "Blueprints.Utils.FindEventGraph.RenamedUbergraph", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFindEventGraphRenamed::RunTest(const FString& Parameters)
{
	FindEventGraphTestUtils::FTempBlueprint TempBlueprint(TEXT("FindEventGraphRenamedBP"));
	UBlueprint* Blueprint = TempBlueprint.Blueprint;
	if (!TestNotNull(TEXT("Blueprint created"), Blueprint))
	{
		return false;
	}

	FBlueprintEditorUtils::RemoveGraphs(Blueprint, TArray<UEdGraph*>(Blueprint->UbergraphPages));
	UEdGraph* CustomGraph = FBlueprintEditorUtils::CreateNewGraph(Blueprint, TEXT("Custom Ubergraph"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
	FBlueprintEditorUtils::AddUbergraphPage(Blueprint, CustomGraph);

	TestEqual(TEXT("Falls back to the only K2 ubergraph"), FBlueprintEditorUtils::FindEventGraph(Blueprint), CustomGraph);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFindEventGraphPrefersNamed, "Blueprints.Utils.FindEventGraph.PrefersEventGraphName", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFindEventGraphPrefersNamed::RunTest(const FString& Parameters)
{
	FindEventGraphTestUtils::FTempBlueprint TempBlueprint(TEXT("FindEventGraphPrefersNamedBP"));
	UBlueprint* Blueprint = TempBlueprint.Blueprint;
	if (!TestNotNull(TEXT("Blueprint created"), Blueprint))
	{
		return false;
	}

	UEdGraph* DefaultGraph = FBlueprintEditorUtils::FindEventGraph(Blueprint);
	UEdGraph* ExtraGraph = FBlueprintEditorUtils::CreateNewGraph(Blueprint, TEXT("Aardvark"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
	FBlueprintEditorUtils::AddUbergraphPage(Blueprint, ExtraGraph);
	Blueprint->UbergraphPages.Swap(0, Blueprint->UbergraphPages.Find(ExtraGraph));

	TestEqual(TEXT("EventGraph wins over an earlier ubergraph page"), FBlueprintEditorUtils::FindEventGraph(Blueprint), DefaultGraph);
	return true;
}

#endif //WITH_DEV_AUTOMATION_TESTS
