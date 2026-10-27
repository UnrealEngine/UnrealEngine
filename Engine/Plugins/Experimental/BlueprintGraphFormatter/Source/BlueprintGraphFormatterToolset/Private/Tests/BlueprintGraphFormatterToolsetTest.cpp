// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintGraphFormatterToolset.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FBlueprintGraphFormatterToolsetSpec, "AIAssistant.Toolsets.BlueprintGraphFormatterToolset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

	FString CaptureError(TFunction<void()> Body)
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler ExceptionHandler;
		ExceptionHandler.CaptureErrorsIn(MoveTemp(Body));
		return ExceptionHandler.GetException();
	}

	static int32 CountOutcomes(const FBlueprintGraphFormatSummary& Summary)
	{
		return Summary.Formatted + Summary.AlreadyFormatted + Summary.Skipped + Summary.Failed;
	}

	TStrongObjectPtr<UBlueprint> Blueprint;
END_DEFINE_SPEC(FBlueprintGraphFormatterToolsetSpec)

void FBlueprintGraphFormatterToolsetSpec::Define()
{
	BeforeEach([this]()
	{
		// The previous It's Blueprint may not be collected yet, and CreateBlueprint asserts on a name clash, so use a unique name.
		const FName BlueprintName = MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("BP_FormatterToolsetTest"));
		Blueprint.Reset(FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), GetTransientPackage(), BlueprintName,
			BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()));
	});

	AfterEach([this]()
	{
		if (Blueprint.IsValid())
		{
			// Unhash the Blueprint and both its classes now so garbage collection can take them. The skeleton class
			// points back at the Blueprint, so leaving it alive keeps the Blueprint reachable.
			for (UClass* Class : { Blueprint->GeneratedClass.Get(), Blueprint->SkeletonGeneratedClass.Get() })
			{
				if (Class)
				{
					Class->ClearFlags(RF_Standalone);
					Class->MarkAsGarbage();
				}
			}
			Blueprint->ClearFlags(RF_Standalone);
			Blueprint->MarkAsGarbage();
		}
		Blueprint.Reset();
	});

	Describe("FormatGraph", [this]()
	{
		It("accounts for exactly one graph when the name matches", [this]()
		{
			const FBlueprintGraphFormatSummary Summary = UBlueprintGraphFormatterToolset::FormatGraph(Blueprint.Get(), TEXT("EventGraph"));
			TestEqual(TEXT("One graph considered"), CountOutcomes(Summary), 1);
		});

		It("matches graph names case-insensitively", [this]()
		{
			const FBlueprintGraphFormatSummary Summary = UBlueprintGraphFormatterToolset::FormatGraph(Blueprint.Get(), TEXT("eventgraph"));
			TestEqual(TEXT("One graph considered"), CountOutcomes(Summary), 1);
		});

		It("raises when the Blueprint is null", [this]()
		{
			const FString Error = CaptureError([]() { UBlueprintGraphFormatterToolset::FormatGraph(nullptr, TEXT("EventGraph")); });
			TestTrue(TEXT("Error mentions the Blueprint"), Error.Contains(TEXT("Blueprint must not be null")));
		});

		It("raises when no graph has the name", [this]()
		{
			const FString Error = CaptureError([this]() { UBlueprintGraphFormatterToolset::FormatGraph(Blueprint.Get(), TEXT("NoSuchGraph")); });
			TestTrue(TEXT("Error names the missing graph"), Error.Contains(TEXT("NoSuchGraph")));
		});
	});

	Describe("FormatAllGraphs", [this]()
	{
		It("accounts for every event graph", [this]()
		{
			const FBlueprintGraphFormatSummary Summary = UBlueprintGraphFormatterToolset::FormatAllGraphs(Blueprint.Get());
			TestEqual(TEXT("Every graph considered"), CountOutcomes(Summary), Blueprint->UbergraphPages.Num() + Blueprint->FunctionGraphs.Num() + Blueprint->MacroGraphs.Num());
			TestEqual(TEXT("Nothing failed"), Summary.Failed, 0);
		});

		It("raises when the Blueprint is null", [this]()
		{
			const FString Error = CaptureError([]() { UBlueprintGraphFormatterToolset::FormatAllGraphs(nullptr); });
			TestTrue(TEXT("Error mentions the Blueprint"), Error.Contains(TEXT("Blueprint must not be null")));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
