// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlueprintGraphFormatterApi.h"
#include "BlueprintGraphFormatterSettings.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Editor/ActiveGraphResolver.h"
#include "Editor/GraphFormatPress.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Knot.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::BlueprintGraphFormatter::PressParity
{
	/** A Blueprint the test owns; it is unhashed on destruction so garbage collection can take it and both its classes. */
	struct FTestBlueprint
	{
		TStrongObjectPtr<UBlueprint> Blueprint;
		UEdGraph* Graph = nullptr;
		/** The node a selection-scoped format selects: the first Print String on the exec row. */
		UEdGraphNode* FirstPrint = nullptr;

		~FTestBlueprint()
		{
			if (!Blueprint.IsValid())
			{
				return;
			}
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
	};

	template <typename NodeType>
	NodeType* AddNode(UEdGraph* Graph, int32 X, int32 Y, TFunctionRef<void(NodeType*)> Setup)
	{
		NodeType* Node = NewObject<NodeType>(Graph);
		Node->CreateNewGuid();
		Node->NodePosX = X;
		Node->NodePosY = Y;
		Setup(Node);
		Node->AllocateDefaultPins();
		Graph->AddNode(Node, /*bFromUI*/ false, /*bSelectNewNode*/ false);
		return Node;
	}

	UK2Node_CallFunction* AddPrintString(UEdGraph* Graph, int32 X, int32 Y)
	{
		return AddNode<UK2Node_CallFunction>(Graph, X, Y, [](UK2Node_CallFunction* Node)
		{
			Node->SetFromFunction(UKismetSystemLibrary::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, PrintString)));
			// Every advanced pin shown makes the node taller than the data wire's row, so the press routes that wire around it.
			Node->AdvancedPinDisplay = ENodeAdvancedPins::Shown;
		});
	}

	// Event -> Print -> Print -> Print, with the event's string feeding the last Print. That wire crosses the two tall
	// Prints between, so the press routes it around them on new reroutes. Nodes start scattered so every one moves.
	void Build(FTestBlueprint& Out)
	{
		const FName Name = MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("BP_FormatterPressParity"));
		Out.Blueprint.Reset(FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), GetTransientPackage(), Name,
			BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()));
		Out.Graph = Out.Blueprint->UbergraphPages[0];
		// The default event nodes are not part of the case.
		for (UEdGraphNode* Node : TArray<UEdGraphNode*>(Out.Graph->Nodes))
		{
			Out.Graph->RemoveNode(Node);
		}

		UK2Node_CustomEvent* Event = AddNode<UK2Node_CustomEvent>(Out.Graph, 0, 0, [](UK2Node_CustomEvent* Node)
		{
			Node->CustomFunctionName = TEXT("PressParityEvent");
		});
		FEdGraphPinType StringType;
		StringType.PinCategory = UEdGraphSchema_K2::PC_String;
		Event->CreateUserDefinedPin(TEXT("Message"), StringType, EGPD_Output);

		UK2Node_CallFunction* First = AddPrintString(Out.Graph, 352, 208);
		UK2Node_CallFunction* Second = AddPrintString(Out.Graph, 96, -320);
		UK2Node_CallFunction* Third = AddPrintString(Out.Graph, 1200, 480);
		Out.FirstPrint = First;

		Event->FindPinChecked(UEdGraphSchema_K2::PN_Then)->MakeLinkTo(First->GetExecPin());
		First->GetThenPin()->MakeLinkTo(Second->GetExecPin());
		Second->GetThenPin()->MakeLinkTo(Third->GetExecPin());
		Event->FindPinChecked(TEXT("Message"))->MakeLinkTo(Third->FindPinChecked(TEXT("InString")));
	}

	/** Every node by its index in the graph: class, position, and each wire as the index and pin name it reaches. */
	TArray<FString> Describe(const UEdGraph* Graph)
	{
		TArray<FString> Lines;
		for (int32 NodeIndex = 0; NodeIndex < Graph->Nodes.Num(); ++NodeIndex)
		{
			const UEdGraphNode* Node = Graph->Nodes[NodeIndex];
			Lines.Add(FString::Printf(TEXT("%d %s at (%d, %d)"), NodeIndex, *Node->GetClass()->GetName(), Node->NodePosX, Node->NodePosY));
			for (const UEdGraphPin* Pin : Node->Pins)
			{
				for (const UEdGraphPin* Linked : Pin->LinkedTo)
				{
					Lines.Add(FString::Printf(TEXT("%d.%s -> %d.%s"), NodeIndex, *Pin->PinName.ToString(),
						Graph->Nodes.IndexOfByKey(Linked->GetOwningNode()), *Linked->PinName.ToString()));
				}
			}
		}
		return Lines;
	}

	int32 CountReroutes(const UEdGraph* Graph)
	{
		int32 Count = 0;
		for (const UEdGraphNode* Node : Graph->Nodes)
		{
			Count += Node->IsA<UK2Node_Knot>() ? 1 : 0;
		}
		return Count;
	}

	/** A press the way the key fires it on a graph with no open editor: no panel, so nodes are measured off screen. */
	void Press(UEdGraph* Graph, const TSet<UEdGraphNode*>& Selection)
	{
		FActiveGraphContext Context;
		Context.Graph = Graph;
		Context.Selection = Selection;
		FGraphFormatPress::Run(Context, FFormatParams::FromSettings(*GetDefault<UBlueprintGraphFormatterSettings>()));
	}

	/** Formats one copy with a press and another through the MCP entry point, then checks both match and a rerun is a no-op. */
	void CheckParity(FAutomationTestBase& Test, bool bWithSelection)
	{
		FTestBlueprint Pressed;
		FTestBlueprint Called;
		Build(Pressed);
		Build(Called);

		Press(Pressed.Graph, bWithSelection ? TSet<UEdGraphNode*>{ Pressed.FirstPrint } : TSet<UEdGraphNode*>());
		const FGraphFormatReport Report = FBlueprintGraphFormatterApi::FormatGraph(Called.Graph,
			bWithSelection ? TSet<UEdGraphNode*>{ Called.FirstPrint } : TSet<UEdGraphNode*>());

		// Without a reroute from the press the case proves nothing about reroutes, so say so instead of passing.
		if (!Test.TestTrue(TEXT("The press routes the data wire on reroutes"), CountReroutes(Pressed.Graph) > 0))
		{
			return;
		}
		Test.TestTrue(TEXT("The MCP format reports a change"), Report.Outcome == EGraphFormatOutcome::Formatted);
		Test.TestEqual(TEXT("The MCP format creates the same reroutes as the press"), CountReroutes(Called.Graph), CountReroutes(Pressed.Graph));

		const TArray<FString> Expected = Describe(Pressed.Graph);
		const TArray<FString> Actual = Describe(Called.Graph);
		Test.TestEqual(TEXT("Same number of nodes and wires"), Actual.Num(), Expected.Num());
		for (int32 Line = 0; Line < FMath::Min(Expected.Num(), Actual.Num()); ++Line)
		{
			Test.TestEqual(TEXT("MCP graph matches the pressed graph"), Actual[Line], Expected[Line]);
		}

		const FGraphFormatReport Again = FBlueprintGraphFormatterApi::FormatGraph(Called.Graph,
			bWithSelection ? TSet<UEdGraphNode*>{ Called.FirstPrint } : TSet<UEdGraphNode*>());
		Test.TestTrue(TEXT("A second MCP format changes nothing"), Again.Outcome == EGraphFormatOutcome::AlreadyFormatted);
		Test.TestEqual(TEXT("A second MCP format leaves the graph as it was"), FString::Join(Describe(Called.Graph), TEXT("\n")), FString::Join(Actual, TEXT("\n")));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterMcpMatchesPressTest, "Editor.BlueprintGraphFormatter.McpFormatMatchesPress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBlueprintGraphFormatterMcpMatchesPressTest::RunTest(const FString& Parameters)
{
	UE::BlueprintGraphFormatter::PressParity::CheckParity(*this, /*bWithSelection*/ false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBlueprintGraphFormatterMcpNodesMatchPressTest, "Editor.BlueprintGraphFormatter.McpFormatNodesMatchesPressWithSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBlueprintGraphFormatterMcpNodesMatchPressTest::RunTest(const FString& Parameters)
{
	UE::BlueprintGraphFormatter::PressParity::CheckParity(*this, /*bWithSelection*/ true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
