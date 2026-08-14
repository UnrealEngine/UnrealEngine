// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AnimNode/UAFAnimTreeEdGraph.h"
#include "AnimNode/UAFAnimTreeEdGraphNode.h"
#include "AnimNode/UAFAnimTreeEdGraphOutputNode.h"
#include "AnimNode/UAFAnimTreeEdGraphSchema.h"
#include "AnimNode/UAFAnimTreeGraphTypes.h"
#include "AnimNode/UAFAnimTreeGraphUtils.h"
#include "EdGraph/EdGraph.h"
#include "UAF/AnimTree/UAFAnimTreeGraphEditorUtils.h"
#include "EdGraph/EdGraphPin.h"
#include "Kismet2/CompilerResultsLog.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodes/UAFApplyAdditiveNode.h"
#include "UAF/AnimNodes/UAFAssetPlayerNode.h"
#include "UAF/AnimNodes/UAFCachePoseNode.h"
#include "UAF/AnimNodes/UAFScalePlayRateNode.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"
#include "UAF/AnimNodes/UAFTwoWayBlendNode.h"
#include "UObject/Package.h"

namespace UE::UAF::AnimNode::Tests
{
	using namespace UE::UAF::UncookedOnly::AnimTreeGraph;

	// The clipboard half of the graph utilities lives in the editor module.
	using AnimNodeEditor::AnimTreeGraph::CanPasteText;
	using AnimNodeEditor::AnimTreeGraph::ExportNodesToText;
	using AnimNodeEditor::AnimTreeGraph::PasteText;

	/** An anim tree plus an empty graph, both transient. */
	struct FTestAnimTree
	{
		UUAFAnimTree* Asset = nullptr;
		UUAFAnimTreeEdGraph* Graph = nullptr;

		FTestAnimTree()
		{
			Asset = NewObject<UUAFAnimTree>(GetTransientPackage(), NAME_None, RF_Transient);
			Graph = NewObject<UUAFAnimTreeEdGraph>(Asset, TEXT("TestGraph"), RF_Transient);
			Graph->Schema = UUAFAnimTreeEdGraphSchema::StaticClass();
			Graph->GetSchema()->CreateDefaultNodesForGraph(*Graph);
		}
	};

	// The descriptor type is always named explicitly: TInstancedStruct<Base>::Make(Derived) has a variadic overload
	// that would otherwise slice the argument down to Base.
	template<typename DescType>
	static UUAFAnimTreeEdGraphNode* AddNode(UUAFAnimTreeEdGraph& Graph, const DescType& Desc)
	{
		FGraphNodeCreator<UUAFAnimTreeEdGraphNode> NodeCreator(Graph);
		UUAFAnimTreeEdGraphNode* Node = NodeCreator.CreateNode(/*bSelectNewNode*/ false);
		Node->NodeData = TInstancedStruct<FUAFAnimNodeDesc>::Make<DescType>(Desc);
		NodeCreator.Finalize();
		return Node;
	}

	static void Link(UUAFAnimTreeEdGraphNode& Child, UEdGraphPin* ParentInputPin)
	{
		ParentInputPin->MakeLinkTo(Child.GetOutputPin());
	}

	static TInstancedStruct<FUAFModifierAnimNodeDesc> MakeScalePlayRate(float Multiplier)
	{
		FUAFScalePlayRateNodeDesc Desc;
		Desc.PlayRateMultiplier.SetConstantValue(Multiplier);
		return TInstancedStruct<FUAFModifierAnimNodeDesc>::Make<FUAFScalePlayRateNodeDesc>(Desc);
	}

	static TInstancedStruct<FUAFModifierAnimNodeDesc> MakeCachePose(bool bPushBack)
	{
		FUAFCachePoseNodeDesc Desc;
		Desc.bPushBackOntoStack = bPushBack;
		return TInstancedStruct<FUAFModifierAnimNodeDesc>::Make<FUAFCachePoseNodeDesc>(Desc);
	}

	/** The baked descriptor held in one of Desc's child node entries. */
	static TInstancedStruct<FUAFAnimNodeDesc> GetBakedChild(const TInstancedStruct<FUAFAnimNodeDesc>& Desc, const FUAFChildNodeEntry& Entry)
	{
		const uint8* DescMemory = Desc.GetMemory();

		if (Entry.Kind == EUAFChildNodeEntryKind::DescEx)
		{
			return Entry.Property->ContainerPtrToValuePtr<FUAFAnimNodeDescEx>(DescMemory)->Get();
		}

		const FInstancedStruct* Nested = Entry.Property->ContainerPtrToValuePtr<FInstancedStruct>(DescMemory);
		TInstancedStruct<FUAFAnimNodeDesc> Result;
		if (Nested->IsValid())
		{
			Result.InitializeAsScriptStruct(Nested->GetScriptStruct(), Nested->GetMemory());
		}

		return Result;
	}

	/**
	 * Compares two baked descriptor trees by type, by every property that is not a child node entry, and by child structure.
	 *
	 * A plain deep compare would not do: the base-plus-modifier-stack split inside FUAFAnimNodeDescEx is authoring
	 * state, and the graph deliberately does not preserve it - a migrated modifier becomes a standalone node, so it
	 * comes back as a nested base rather than a stack entry. Only the baked chain has to match.
	 */
	static bool CompareBakedTrees(
		const TInstancedStruct<FUAFAnimNodeDesc>& Expected,
		const TInstancedStruct<FUAFAnimNodeDesc>& Actual,
		const FString& Path,
		FString& OutError)
	{
		if (Expected.IsValid() != Actual.IsValid())
		{
			OutError = FString::Printf(TEXT("%s: expected %s, got %s"), *Path,
				Expected.IsValid() ? TEXT("a descriptor") : TEXT("nothing"),
				Actual.IsValid() ? TEXT("a descriptor") : TEXT("nothing"));
			return false;
		}

		if (!Expected.IsValid())
		{
			return true;
		}

		const UScriptStruct* Struct = Expected.GetScriptStruct();
		if (Struct != Actual.GetScriptStruct())
		{
			OutError = FString::Printf(TEXT("%s: expected type %s, got %s"), *Path,
				*Struct->GetName(), *Actual.GetScriptStruct()->GetName());
			return false;
		}

		for (const FProperty* Property = Struct->PropertyLink; Property != nullptr; Property = Property->PropertyLinkNext)
		{
			if (IsChildNodeEntryProperty(Property))
			{
				continue;
			}

			if (!Property->Identical_InContainer(Expected.GetMemory(), Actual.GetMemory()))
			{
				OutError = FString::Printf(TEXT("%s: property %s differs"), *Path, *Property->GetName());
				return false;
			}
		}

		for (const FUAFChildNodeEntry& Entry : GetChildNodeEntries(Struct))
		{
			const FString ChildPath = FString::Printf(TEXT("%s.%s"), *Path, *Entry.Name.ToString());
			if (!CompareBakedTrees(GetBakedChild(Expected, Entry), GetBakedChild(Actual, Entry), ChildPath, OutError))
			{
				return false;
			}
		}

		return true;
	}

	/** Whether the child node entry list for DescStruct is exactly ExpectedNames, in order. */
	static bool HasChildNodeEntries(const UScriptStruct* DescStruct, TConstArrayView<FName> ExpectedNames)
	{
		const TConstArrayView<FUAFChildNodeEntry> Entries = GetChildNodeEntries(DescStruct);
		if (Entries.Num() != ExpectedNames.Num())
		{
			return false;
		}

		for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
		{
			if (Entries[EntryIndex].Name != ExpectedNames[EntryIndex])
			{
				return false;
			}
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeGraph_ChildNodeEntries, "Animation.AnimNext.Editor.AnimTree.ChildNodeEntries", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeGraph_ChildNodeEntries::RunTest(const FString& InParameters)
	{
		const FName InputName = GET_MEMBER_NAME_CHECKED(FUAFModifierAnimNodeDesc, Input);

		TestTrue(TEXT("Two Way Blend exposes InputA then InputB"),
			HasChildNodeEntries(FUAFTwoWayBlendDesc::StaticStruct(),
				{ GET_MEMBER_NAME_CHECKED(FUAFTwoWayBlendDesc, InputA), GET_MEMBER_NAME_CHECKED(FUAFTwoWayBlendDesc, InputB) }));

		TestTrue(TEXT("Apply Additive exposes BaseNode then AdditiveNode"),
			HasChildNodeEntries(FUAFApplyAdditiveNodeDesc::StaticStruct(),
				{ GET_MEMBER_NAME_CHECKED(FUAFApplyAdditiveNodeDesc, BaseNode), GET_MEMBER_NAME_CHECKED(FUAFApplyAdditiveNodeDesc, AdditiveNode) }));

		TestTrue(TEXT("Scale Play Rate exposes its inherited Input"),
			HasChildNodeEntries(FUAFScalePlayRateNodeDesc::StaticStruct(), { InputName }));

		TestTrue(TEXT("Cache Pose exposes its inherited Input"),
			HasChildNodeEntries(FUAFCachePoseNodeDesc::StaticStruct(), { InputName }));

		TestTrue(TEXT("Sequence Player has no child node entries"),
			HasChildNodeEntries(FUAFSequencePlayerNodeDesc::StaticStruct(), {}));

		// Asset Player declares a TInstancedStruct<FUAFTransitionDesc>. That is a transition, not a pose, so it must
		// not be mistaken for a child.
		TestTrue(TEXT("Asset Player's transition is not treated as a child node entry"),
			HasChildNodeEntries(FUAFAssetPlayerNodeDesc::StaticStruct(), {}));

		TestTrue(TEXT("The descriptor base itself has no child node entries"),
			HasChildNodeEntries(FUAFAnimNodeDesc::StaticStruct(), {}));

		const TArray<const UScriptStruct*> Instantiable = GetInstantiableDescStructs();

		TestFalse(TEXT("The descriptor base is not placeable"), Instantiable.Contains(FUAFAnimNodeDesc::StaticStruct()));
		TestFalse(TEXT("The modifier base is not placeable"), Instantiable.Contains(FUAFModifierAnimNodeDesc::StaticStruct()));
		TestTrue(TEXT("Modifiers are placeable"), Instantiable.Contains(FUAFScalePlayRateNodeDesc::StaticStruct()));
		TestTrue(TEXT("Two Way Blend is placeable"), Instantiable.Contains(FUAFTwoWayBlendDesc::StaticStruct()));

		for (const UScriptStruct* Struct : Instantiable)
		{
			if (!TestFalse(FString::Printf(TEXT("%s is not marked Hidden"), *Struct->GetName()), Struct->HasMetaData(TEXT("Hidden"))))
			{
				break;
			}
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeGraph_RoundTrip, "Animation.AnimNext.Editor.AnimTree.RoundTrip", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeGraph_RoundTrip::RunTest(const FString& InParameters)
	{
		// A tree with a modifier stack on each leg and another wrapping the whole thing, which is the shape the graph
		// has to flatten into standalone nodes and then rebuild.
		FUAFTwoWayBlendDesc Blend;
		Blend.bSyncPhase = false;
		Blend.bUpdateAlphaOnBlendOut = true;
		Blend.Alpha.SetConstantValue(0.25f);
		Blend.InputA = FUAFAnimNodeDescEx::Make(
			TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(FUAFSequencePlayerNodeDesc()),
			{ MakeScalePlayRate(2.5f), MakeCachePose(true) });
		Blend.InputB = FUAFAnimNodeDescEx::Make(
			TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(FUAFSequencePlayerNodeDesc()),
			{ MakeScalePlayRate(0.5f) });

		const FUAFAnimNodeDescEx Source = FUAFAnimNodeDescEx::Make(
			TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFTwoWayBlendDesc>(Blend),
			{ MakeScalePlayRate(3.0f) });

		FTestAnimTree Tree;
		Tree.Asset->NodeDesc = Source;

		InitializeGraphFromNodeDesc(*Tree.Graph, *Tree.Asset);

		// Blend, two sequence players, three scales, one cache pose, plus the output node.
		TestEqual(TEXT("Every descriptor became its own node"), Tree.Graph->Nodes.Num(), 8);

		FCompilerResultsLog Log;
		Log.SetSilentMode(true);
		const bool bCompiled = CompileGraphToNodeDesc(*Tree.Graph, *Tree.Asset, Log);

		TestTrue(TEXT("A migrated graph compiles without errors"), bCompiled);
		TestEqual(TEXT("A migrated graph compiles without warnings"), Log.NumWarnings, 0);

		FString CompareError;
		const bool bMatches = CompareBakedTrees(Source.Get(), Tree.Asset->NodeDesc.Get(), TEXT("NodeDesc"), CompareError);
		TestTrue(FString::Printf(TEXT("The compiled tree matches the original (%s)"), *CompareError), bMatches);

		TestFalse(TEXT("Compiling clears the graph's modified flag"), Tree.Graph->bModifiedSinceCompile);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeGraph_Diagnostics, "Animation.AnimNext.Editor.AnimTree.Diagnostics", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeGraph_Diagnostics::RunTest(const FString& InParameters)
	{
		// An empty graph is legal but useless, so it warns rather than errors.
		{
			FTestAnimTree Tree;
			FCompilerResultsLog Log;
			Log.SetSilentMode(true);

			TestTrue(TEXT("An empty graph compiles"), CompileGraphToNodeDesc(*Tree.Graph, *Tree.Asset, Log));
			TestEqual(TEXT("An empty graph warns once"), Log.NumWarnings, 1);
			TestFalse(TEXT("An empty graph produces no descriptor"), Tree.Asset->NodeDesc.IsValid());
		}

		// A disabled node compiles to its first child.
		{
			FTestAnimTree Tree;
			UUAFAnimTreeEdGraphNode* Leaf = AddNode(*Tree.Graph, FUAFSequencePlayerNodeDesc());

			FUAFScalePlayRateNodeDesc ScaleDesc;
			ScaleDesc.PlayRateMultiplier.SetConstantValue(4.0f);
			UUAFAnimTreeEdGraphNode* Scale = AddNode(*Tree.Graph, ScaleDesc);
			// bUserAction must stay true, as it is in the editor's own disable command: a node disabled without it
			// looks like an automatically placed ghost node, and MakeLinkTo re-enables those.
			Scale->SetEnabledState(ENodeEnabledState::Disabled);

			Link(*Leaf, Scale->GetInputPin(GET_MEMBER_NAME_CHECKED(FUAFModifierAnimNodeDesc, Input)));
			Link(*Scale, Tree.Graph->FindOutputNode()->GetInputPin());

			FCompilerResultsLog Log;
			Log.SetSilentMode(true);

			TestTrue(TEXT("A graph with a disabled node compiles"), CompileGraphToNodeDesc(*Tree.Graph, *Tree.Asset, Log));

			const UScriptStruct* CompiledStruct = Tree.Asset->NodeDesc.Get().GetScriptStruct();
			TestTrue(FString::Printf(TEXT("A disabled node is skipped to its child (got %s)"),
					CompiledStruct != nullptr ? *CompiledStruct->GetName() : TEXT("nothing")),
				CompiledStruct == FUAFSequencePlayerNodeDesc::StaticStruct());
		}

		// An unconnected input is reported but does not stop the compile, whatever the node type.
		{
			FTestAnimTree Tree;
			UUAFAnimTreeEdGraphNode* Scale = AddNode(*Tree.Graph, FUAFScalePlayRateNodeDesc());
			Link(*Scale, Tree.Graph->FindOutputNode()->GetInputPin());

			FCompilerResultsLog Log;
			Log.SetSilentMode(true);

			TestTrue(TEXT("An unconnected single-input node still compiles"), CompileGraphToNodeDesc(*Tree.Graph, *Tree.Asset, Log));
			TestEqual(TEXT("The unconnected input warns"), Log.NumWarnings, 1);
			TestTrue(TEXT("The offending node is flagged"), Scale->bHasCompilerMessage);
		}

		// A node with several inputs may be usable with one leg empty, so that also only warns.
		{
			FTestAnimTree Tree;
			UUAFAnimTreeEdGraphNode* Leaf = AddNode(*Tree.Graph, FUAFSequencePlayerNodeDesc());
			UUAFAnimTreeEdGraphNode* Blend = AddNode(*Tree.Graph, FUAFTwoWayBlendDesc());

			Link(*Leaf, Blend->GetInputPin(GET_MEMBER_NAME_CHECKED(FUAFTwoWayBlendDesc, InputA)));
			Link(*Blend, Tree.Graph->FindOutputNode()->GetInputPin());

			FCompilerResultsLog Log;
			Log.SetSilentMode(true);

			TestTrue(TEXT("A half-connected blend still compiles"), CompileGraphToNodeDesc(*Tree.Graph, *Tree.Asset, Log));
			TestEqual(TEXT("The empty leg warns"), Log.NumWarnings, 1);
			TestEqual(TEXT("The blend records one message"), Blend->GetCompilerMessages().Num(), 1);
		}

		// A node can have more than one thing wrong with it, and every problem should be kept.
		{
			FTestAnimTree Tree;
			UUAFAnimTreeEdGraphNode* Blend = AddNode(*Tree.Graph, FUAFTwoWayBlendDesc());
			Link(*Blend, Tree.Graph->FindOutputNode()->GetInputPin());

			FCompilerResultsLog Log;
			Log.SetSilentMode(true);
			CompileGraphToNodeDesc(*Tree.Graph, *Tree.Asset, Log);

			TestEqual(TEXT("Both empty legs are recorded"), Blend->GetCompilerMessages().Num(), 2);
			TestTrue(TEXT("The badge mentions the first input"), Blend->ErrorMsg.Contains(TEXT("InputA")));
			TestTrue(TEXT("The badge mentions the second input too"), Blend->ErrorMsg.Contains(TEXT("InputB")));

			// Recompiling must not accumulate across runs.
			FCompilerResultsLog SecondLog;
			SecondLog.SetSilentMode(true);
			CompileGraphToNodeDesc(*Tree.Graph, *Tree.Asset, SecondLog);
			TestEqual(TEXT("Recompiling replaces messages rather than appending"), Blend->GetCompilerMessages().Num(), 2);
		}

		// The schema makes fan-out unauthorable, but a migrated or pasted graph can still contain it.
		{
			FTestAnimTree Tree;
			UUAFAnimTreeEdGraphNode* Shared = AddNode(*Tree.Graph, FUAFSequencePlayerNodeDesc());
			UUAFAnimTreeEdGraphNode* Blend = AddNode(*Tree.Graph, FUAFTwoWayBlendDesc());

			Link(*Shared, Blend->GetInputPin(GET_MEMBER_NAME_CHECKED(FUAFTwoWayBlendDesc, InputA)));
			Link(*Shared, Blend->GetInputPin(GET_MEMBER_NAME_CHECKED(FUAFTwoWayBlendDesc, InputB)));
			Link(*Blend, Tree.Graph->FindOutputNode()->GetInputPin());

			TestEqual(TEXT("The test built a fan-out"), Shared->GetOutputPin()->LinkedTo.Num(), 2);

			FCompilerResultsLog Log;
			Log.SetSilentMode(true);

			TestFalse(TEXT("A shared pose fails to compile"), CompileGraphToNodeDesc(*Tree.Graph, *Tree.Asset, Log));
		}

		// A cycle must be reported rather than recursed into.
		{
			FTestAnimTree Tree;
			UUAFAnimTreeEdGraphNode* First = AddNode(*Tree.Graph, FUAFScalePlayRateNodeDesc());
			UUAFAnimTreeEdGraphNode* Second = AddNode(*Tree.Graph, FUAFCachePoseNodeDesc());

			const FName InputName = GET_MEMBER_NAME_CHECKED(FUAFModifierAnimNodeDesc, Input);
			Link(*First, Second->GetInputPin(InputName));
			Link(*Second, First->GetInputPin(InputName));
			Link(*Second, Tree.Graph->FindOutputNode()->GetInputPin());

			FCompilerResultsLog Log;
			Log.SetSilentMode(true);

			TestFalse(TEXT("A cycle fails to compile"), CompileGraphToNodeDesc(*Tree.Graph, *Tree.Asset, Log));
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeGraph_Clipboard, "Animation.AnimNext.Editor.AnimTree.Clipboard", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeGraph_Clipboard::RunTest(const FString& InParameters)
	{
		const FName ModifierInputName = GET_MEMBER_NAME_CHECKED(FUAFModifierAnimNodeDesc, Input);

		// Copying two connected nodes and pasting them back should give two more nodes, still connected to each other.
		{
			FTestAnimTree Tree;
			UUAFAnimTreeEdGraphNode* Leaf = AddNode(*Tree.Graph, FUAFSequencePlayerNodeDesc());
			UUAFAnimTreeEdGraphNode* Scale = AddNode(*Tree.Graph, FUAFScalePlayRateNodeDesc());
			Link(*Leaf, Scale->GetInputPin(ModifierInputName));

			TSet<UObject*> Selection;
			Selection.Add(Leaf);
			Selection.Add(Scale);

			const FString Exported = ExportNodesToText(Selection);
			TestFalse(TEXT("Selected nodes export to text"), Exported.IsEmpty());
			TestTrue(TEXT("Exported node text is recognised as pasteable"), CanPasteText(*Tree.Graph, Exported));

			const int32 NodesBefore = Tree.Graph->Nodes.Num();
			const FGraphBuildResult Result = PasteText(*Tree.Graph, FVector2f(400.0f, 0.0f), Exported);

			TestEqual(TEXT("Pasting adds a copy of each node"), Tree.Graph->Nodes.Num(), NodesBefore + 2);
			TestEqual(TEXT("Both copies are reported"), Result.CreatedNodes.Num(), 2);

			// The pasted scale node should be fed by the pasted leaf, not by the original.
			const UUAFAnimTreeEdGraphNode* PastedScale = nullptr;
			for (UUAFAnimTreeEdGraphNode* Created : Result.CreatedNodes)
			{
				if (Created->NodeData.GetScriptStruct() == FUAFScalePlayRateNodeDesc::StaticStruct())
				{
					PastedScale = Created;
				}
			}

			if (TestNotNull(TEXT("A scale node was pasted"), PastedScale))
			{
				if (PastedScale) // hack workaround for static analysis not realizing TestNotNull tests for null...
				{
					const UEdGraphPin* PastedInput = PastedScale->GetInputPin(ModifierInputName);
					TestEqual(TEXT("The pasted connection was kept"), PastedInput->LinkedTo.Num(), 1);
					TestFalse(TEXT("The copy is wired to the other copy, not the original"),
						PastedInput->LinkedTo.Contains(Leaf->GetOutputPin()));
				}
			}
		}

		// The output node cannot be copied, so a selection containing only it exports nothing.
		{
			FTestAnimTree Tree;
			TSet<UObject*> Selection;
			Selection.Add(Tree.Graph->FindOutputNode());

			TestTrue(TEXT("The output node is not copyable"), ExportNodesToText(Selection).IsEmpty());
		}

		// Pasting an FUAFAnimNodeDescEx, as copied from a details panel, rebuilds its whole chain.
		{
			const FUAFAnimNodeDescEx Source = FUAFAnimNodeDescEx::Make(
				TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(FUAFSequencePlayerNodeDesc()),
				{ MakeScalePlayRate(2.0f), MakeCachePose(true) });

			FString ExportedText;
			FUAFAnimNodeDescEx::StaticStruct()->ExportText(ExportedText, &Source, &Source, nullptr, PPF_None, nullptr);

			FTestAnimTree Tree;
			TestTrue(TEXT("A descriptor blob is recognised as pasteable"), CanPasteText(*Tree.Graph, ExportedText));

			const FGraphBuildResult Result = PasteText(*Tree.Graph, FVector2f::ZeroVector, ExportedText);
			TestEqual(TEXT("The base and both modifiers each became a node"), Result.CreatedNodes.Num(), 3);
			TestTrue(TEXT("The outermost modifier is reported as the root"),
				Result.RootNode != nullptr && Result.RootNode->NodeData.GetScriptStruct() == FUAFCachePoseNodeDesc::StaticStruct());
		}

		// Pasting a bare descriptor, the form FInstancedStruct exports, makes a single node.
		{
			FUAFScalePlayRateNodeDesc ScaleDesc;
			ScaleDesc.PlayRateMultiplier.SetConstantValue(3.0f);
			const TInstancedStruct<FUAFAnimNodeDesc> Source =
				TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFScalePlayRateNodeDesc>(ScaleDesc);

			FString ExportedText;
			FInstancedStruct::StaticStruct()->ExportText(ExportedText, &static_cast<const FInstancedStruct&>(Source),
				&static_cast<const FInstancedStruct&>(Source), nullptr, PPF_None, nullptr);

			FTestAnimTree Tree;
			TestTrue(TEXT("A bare descriptor is recognised as pasteable"), CanPasteText(*Tree.Graph, ExportedText));

			const FGraphBuildResult Result = PasteText(*Tree.Graph, FVector2f::ZeroVector, ExportedText);
			TestEqual(TEXT("One node was created"), Result.CreatedNodes.Num(), 1);
			TestTrue(TEXT("It kept the descriptor type"),
				Result.RootNode != nullptr && Result.RootNode->NodeData.GetScriptStruct() == FUAFScalePlayRateNodeDesc::StaticStruct());
		}

		// Text that means nothing must be rejected rather than producing an empty node.
		{
			FTestAnimTree Tree;
			TestFalse(TEXT("Arbitrary text is not pasteable"), CanPasteText(*Tree.Graph, TEXT("just some words")));
			TestFalse(TEXT("Empty text is not pasteable"), CanPasteText(*Tree.Graph, FString()));
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeGraph_Editing, "Animation.AnimNext.Editor.AnimTree.Editing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeGraph_Editing::RunTest(const FString& InParameters)
	{
		const FName ModifierInputName = GET_MEMBER_NAME_CHECKED(FUAFModifierAnimNodeDesc, Input);

		// Deleting out of the middle of a chain must not sever the tree below it.
		{
			FTestAnimTree Tree;
			UUAFAnimTreeEdGraphNode* Leaf = AddNode(*Tree.Graph, FUAFSequencePlayerNodeDesc());
			UUAFAnimTreeEdGraphNode* Middle = AddNode(*Tree.Graph, FUAFScalePlayRateNodeDesc());
			UUAFAnimTreeEdGraphOutputNode* OutputNode = Tree.Graph->FindOutputNode();

			Link(*Leaf, Middle->GetInputPin(ModifierInputName));
			Link(*Middle, OutputNode->GetInputPin());

			RemoveNodePreservingConnections(*Middle);

			TestTrue(TEXT("Deleting a node rejoins its child to its consumer"),
				OutputNode->GetInputPin()->LinkedTo.Contains(Leaf->GetOutputPin()));

			FCompilerResultsLog Log;
			Log.SetSilentMode(true);
			TestTrue(TEXT("The graph still compiles after a delete"), CompileGraphToNodeDesc(*Tree.Graph, *Tree.Asset, Log));
			TestTrue(TEXT("The surviving child became the root"),
				Tree.Asset->NodeDesc.Get().GetScriptStruct() == FUAFSequencePlayerNodeDesc::StaticStruct());
		}

		// Dragging off an already-connected output splices the new node in rather than stealing the connection.
		{
			FTestAnimTree Tree;
			UUAFAnimTreeEdGraphNode* Leaf = AddNode(*Tree.Graph, FUAFSequencePlayerNodeDesc());
			UUAFAnimTreeEdGraphOutputNode* OutputNode = Tree.Graph->FindOutputNode();
			Link(*Leaf, OutputNode->GetInputPin());

			UUAFAnimTreeEdGraphNode* Inserted = AddNode(*Tree.Graph, FUAFScalePlayRateNodeDesc());
			Inserted->AutowireNewNode(Leaf->GetOutputPin());

			TestTrue(TEXT("The leaf now feeds the inserted node"),
				Inserted->GetInputPin(ModifierInputName)->LinkedTo.Contains(Leaf->GetOutputPin()));
			TestTrue(TEXT("The inserted node took over the old consumer"),
				OutputNode->GetInputPin()->LinkedTo.Contains(Inserted->GetOutputPin()));
			TestEqual(TEXT("The leaf still feeds exactly one consumer"), Leaf->GetOutputPin()->LinkedTo.Num(), 1);
		}

		// The same, dragging from an occupied input: the displaced child moves under the new node.
		{
			FTestAnimTree Tree;
			UUAFAnimTreeEdGraphNode* Leaf = AddNode(*Tree.Graph, FUAFSequencePlayerNodeDesc());
			UUAFAnimTreeEdGraphOutputNode* OutputNode = Tree.Graph->FindOutputNode();
			Link(*Leaf, OutputNode->GetInputPin());

			UUAFAnimTreeEdGraphNode* Inserted = AddNode(*Tree.Graph, FUAFScalePlayRateNodeDesc());
			Inserted->AutowireNewNode(OutputNode->GetInputPin());

			TestTrue(TEXT("The inserted node feeds the output"),
				OutputNode->GetInputPin()->LinkedTo.Contains(Inserted->GetOutputPin()));
			TestTrue(TEXT("The displaced leaf moved under the inserted node"),
				Inserted->GetInputPin(ModifierInputName)->LinkedTo.Contains(Leaf->GetOutputPin()));
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeGraph_Schema, "Animation.AnimNext.Editor.AnimTree.Schema", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeGraph_Schema::RunTest(const FString& InParameters)
	{
		FTestAnimTree Tree;
		const UUAFAnimTreeEdGraphSchema* Schema = CastChecked<UUAFAnimTreeEdGraphSchema>(Tree.Graph->GetSchema());

		UUAFAnimTreeEdGraphOutputNode* OutputNode = Tree.Graph->FindOutputNode();
		TestNotNull(TEXT("A new graph has an output node"), OutputNode);
		TestFalse(TEXT("The output node cannot be deleted"), OutputNode->CanUserDeleteNode());

		UUAFAnimTreeEdGraphNode* FirstLeaf = AddNode(*Tree.Graph, FUAFSequencePlayerNodeDesc());
		UUAFAnimTreeEdGraphNode* SecondLeaf = AddNode(*Tree.Graph, FUAFSequencePlayerNodeDesc());
		UUAFAnimTreeEdGraphNode* Blend = AddNode(*Tree.Graph, FUAFTwoWayBlendDesc());

		UEdGraphPin* InputAPin = Blend->GetInputPin(GET_MEMBER_NAME_CHECKED(FUAFTwoWayBlendDesc, InputA));
		UEdGraphPin* InputBPin = Blend->GetInputPin(GET_MEMBER_NAME_CHECKED(FUAFTwoWayBlendDesc, InputB));

		TestTrue(TEXT("A pose connects to a free input"), Schema->TryCreateConnection(FirstLeaf->GetOutputPin(), InputAPin));

		// One pose feeds one consumer, so reusing the leaf moves it rather than sharing it.
		TestTrue(TEXT("Reusing a pose is allowed"), Schema->TryCreateConnection(FirstLeaf->GetOutputPin(), InputBPin));
		TestEqual(TEXT("Reusing a pose moves it instead of sharing it"), FirstLeaf->GetOutputPin()->LinkedTo.Num(), 1);
		TestTrue(TEXT("The pose moved to the second input"), InputBPin->LinkedTo.Contains(FirstLeaf->GetOutputPin()));
		TestEqual(TEXT("The first input was vacated"), InputAPin->LinkedTo.Num(), 0);

		// One input holds one pose, so a second source replaces the first.
		TestTrue(TEXT("Filling an occupied input is allowed"), Schema->TryCreateConnection(SecondLeaf->GetOutputPin(), InputBPin));
		TestEqual(TEXT("An occupied input holds only the new pose"), InputBPin->LinkedTo.Num(), 1);
		TestEqual(TEXT("The displaced pose is disconnected"), FirstLeaf->GetOutputPin()->LinkedTo.Num(), 0);

		Schema->TryCreateConnection(Blend->GetOutputPin(), OutputNode->GetInputPin());

		const FPinConnectionResponse LoopResponse = Schema->CanCreateConnection(
			Blend->GetOutputPin(), Blend->GetInputPin(GET_MEMBER_NAME_CHECKED(FUAFTwoWayBlendDesc, InputA)));
		TestEqual(TEXT("A node cannot feed itself"), LoopResponse.Response, CONNECT_RESPONSE_DISALLOW);

		const FPinConnectionResponse IndirectLoopResponse = Schema->CanCreateConnection(
			Blend->GetOutputPin(), SecondLeaf->GetOutputPin());
		TestEqual(TEXT("Two outputs cannot connect"), IndirectLoopResponse.Response, CONNECT_RESPONSE_DISALLOW);

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
