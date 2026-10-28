// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlueprintGraphFormatterToolset.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraphNode_Comment.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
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

	Describe("GetNodeLayouts", [this]()
	{
		It("sizes every node at its position with pins on the node edge", [this]()
		{
			const UEdGraph* EventGraph = FBlueprintEditorUtils::FindEventGraph(Blueprint.Get());
			if (!TestNotNull(TEXT("Event graph"), EventGraph) || !TestTrue(TEXT("Graph has nodes"), EventGraph->Nodes.Num() > 0))
			{
				return;
			}
			const TArray<FBlueprintGraphNodeLayout> Layouts = UBlueprintGraphFormatterToolset::GetNodeLayouts(Blueprint.Get(), TEXT("EventGraph"));
			TestEqual(TEXT("One layout per node"), Layouts.Num(), EventGraph->Nodes.Num());
			int32 PinCount = 0;
			for (const FBlueprintGraphNodeLayout& Layout : Layouts)
			{
				if (!TestNotNull(TEXT("Node"), Layout.Node.Get()))
				{
					continue;
				}
				TestEqual(TEXT("Position"), Layout.Position, FIntPoint(Layout.Node->NodePosX, Layout.Node->NodePosY));
				TestTrue(TEXT("Size is positive"), Layout.Size.X > 0.0 && Layout.Size.Y > 0.0);
				TestFalse(TEXT("Measured, not estimated"), Layout.bEstimated);
				for (const FBlueprintGraphPinLayout& Pin : Layout.Pins)
				{
					++PinCount;
					TestTrue(TEXT("Attach Y inside node"), Pin.AttachPoint.Y > 0.0 && Pin.AttachPoint.Y < Layout.Size.Y);
					TestEqual(TEXT("Attach X on the node edge"), Pin.AttachPoint.X, Pin.Direction == EGPD_Output ? Layout.Size.X : 0.0, 0.01);
				}
			}
			TestTrue(TEXT("Default event nodes expose pins"), PinCount > 0);
		});

		It("measures a comment box title bar and its bubble only while shown", [this]()
		{
			UEdGraph* EventGraph = FBlueprintEditorUtils::FindEventGraph(Blueprint.Get());
			UEdGraphNode_Comment* Comment = NewObject<UEdGraphNode_Comment>(EventGraph);
			Comment->CreateNewGuid();
			Comment->NodeComment = TEXT("Comment box");
			Comment->NodeWidth = 400;
			Comment->NodeHeight = 200;
			EventGraph->AddNode(Comment, false, false);

			const auto MeasureComment = [this, Comment]() -> TOptional<FBlueprintGraphNodeLayout>
			{
				const TArray<FBlueprintGraphNodeLayout> Layouts = UBlueprintGraphFormatterToolset::GetNodeLayouts(Blueprint.Get(), TEXT("EventGraph"));
				const FBlueprintGraphNodeLayout* Found = Layouts.FindByPredicate([Comment](const FBlueprintGraphNodeLayout& Entry) { return Entry.Node == Comment; });
				return Found ? TOptional<FBlueprintGraphNodeLayout>(*Found) : TOptional<FBlueprintGraphNodeLayout>();
			};

			// A new comment box shows its pinned bubble by default.
			TOptional<FBlueprintGraphNodeLayout> Layout = MeasureComment();
			if (!TestTrue(TEXT("Comment box was measured"), Layout.IsSet()))
			{
				return;
			}
			TestEqual(TEXT("Comment box keeps its stored size"), Layout->Size, FVector2D(400.0, 200.0));
			TestTrue(TEXT("Title bar is shorter than the box"), Layout->CommentTitleBarHeight > 0.0f && Layout->CommentTitleBarHeight < Layout->Size.Y);
			TestTrue(TEXT("Comment box has no pins"), Layout->Pins.IsEmpty());
			TestTrue(TEXT("Shown bubble has a height"), Layout->BubbleHeight > 0.0f);

			Comment->bCommentBubbleVisible = false;
			Comment->bCommentBubbleVisible_InDetailsPanel = false;
			Layout = MeasureComment();
			TestTrue(TEXT("Hidden bubble has no height"), Layout.IsSet() && Layout->BubbleHeight == 0.0f);
		});

		It("raises when no graph has the name", [this]()
		{
			const FString Error = CaptureError([this]() { UBlueprintGraphFormatterToolset::GetNodeLayouts(Blueprint.Get(), TEXT("NoSuchGraph")); });
			TestTrue(TEXT("Error names the missing graph"), Error.Contains(TEXT("NoSuchGraph")));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
