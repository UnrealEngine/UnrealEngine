// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Misc/ScopeExit.h"
#include "RigMapperDefinition.h"
#include "RigMapperDefinitionService.h"
#include "RigMapperEditorGraphUtils.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraph.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraphNode.h"
#include "RigMapperGraphService.h"
#include "UObject/Package.h"

#include <limits>

namespace UE::RigMapper::EditorGraph::Tests::GraphEdit
{
	static URigMapperDefinition* MakeEmptyDefinition()
	{
		return NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transactional);
	}

	static FRigMapperScriptNodeSpec Spec(ERigMapperFeatureType InType, const FString& InName)
	{
		FRigMapperScriptNodeSpec Result;
		Result.NodeType = InType;
		Result.Name = InName;
		return Result;
	}

	static bool HasNode(const FRigMapperScriptNodeList& InList, const TCHAR* InName)
	{
		return InList.Nodes.ContainsByPredicate([InName](const FRigMapperScriptNodeInfo& Node)
		{
			return Node.Name.Equals(InName, ESearchCase::CaseSensitive);
		});
	}

	static FRigMapperScriptLinkSpec Link(const FString& InFrom, const FString& InTo, int32 InIndex = INDEX_NONE, bool bReplace = false)
	{
		FRigMapperScriptLinkSpec Result;
		Result.FromName = InFrom;
		Result.ToName = InTo;
		Result.InputIndex = InIndex;
		Result.bReplaceExisting = bReplace;
		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperGraphEditChainTest,
	"RigMapper.GraphEdit.Chain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperGraphEditChainTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::GraphEdit;
	UTransactor* PreviousTrans = GEditor ? GEditor->Trans.Get() : nullptr;
	UTransBuffer* PrivateUndo = NewObject<UTransBuffer>();
	PrivateUndo->Initialize(4 * 1024 * 1024);
	if (GEditor)
	{
		GEditor->Trans = PrivateUndo;
	}
	ON_SCOPE_EXIT
	{
		if (GEditor)
		{
			GEditor->Trans = PreviousTrans;
		}
	};
	URigMapperDefinition* Definition = MakeEmptyDefinition();
	if (!TestTrue(TEXT("Add input"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Input, TEXT("A"))).bSucceeded)
		|| !TestTrue(TEXT("Add weighted sum"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::WeightedSum, TEXT("Blend"))).bSucceeded)
		|| !TestTrue(TEXT("Add SDK"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::SDK, TEXT("Remap"))).bSucceeded)
		|| !TestTrue(TEXT("Add output"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Output, TEXT("Y"))).bSucceeded))
	{
		return false;
	}
	// Save applies the graph only while it reports unapplied edits; AddNode alone must set that.
	if (const URigMapperDefinitionEditorGraph* AddedGraph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition))
	{
		TestTrue(TEXT("AddNode marks the graph as holding unapplied edits"), AddedGraph->IsDefinitionOutOfSync());
	}

	TestTrue(TEXT("Connect A to Blend"), FRigMapperGraphService::Connect(Definition, Link(TEXT("A"), TEXT("Blend"), 0)).bSucceeded);
	TestTrue(TEXT("Connect Blend to Remap"), FRigMapperGraphService::Connect(Definition, Link(TEXT("Blend"), TEXT("Remap"), 0)).bSucceeded);
	TestTrue(TEXT("Connect Remap to Y"), FRigMapperGraphService::Connect(Definition, Link(TEXT("Remap"), TEXT("Y"), 0)).bSucceeded);

	FRigMapperScriptWeightedInput Weighted;
	Weighted.Name = TEXT("A");
	Weighted.Weight = 0.5;
	FRigMapperFeatureRange Range;
	Range.bHasLowerBound = true;
	Range.LowerBound = 0.0;
	Range.bHasUpperBound = true;
	Range.UpperBound = 1.0;
	TestTrue(TEXT("Set WeightedSum"),
		FRigMapperGraphService::SetWeightedSum(Definition, TEXT("Blend"), { Weighted }, true, Range).bSucceeded);

	TArray<FRigMapperSdkKey> Keys;
	Keys.Add({ 0.0, 0.0 });
	Keys.Add({ 1.0, 0.8 });
	TestTrue(TEXT("Set SDK keys"), FRigMapperGraphService::SetSdkKeys(Definition, TEXT("Remap"), Keys).bSucceeded);

	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition);
	if (!TestNotNull(TEXT("Graph is initialized"), Graph))
	{
		return false;
	}
	URigMapperDefinition* Scratch = NewObject<URigMapperDefinition>();
	Graph->ApplyToDefinition(Scratch);
	TestTrue(TEXT("Scratch has input A"), Scratch->Inputs.Contains(TEXT("A")));
	if (!TestTrue(TEXT("Scratch has output Y"), Scratch->Outputs.Contains(TEXT("Y"))))
	{
		return false;
	}
	TestEqual(TEXT("Y is driven by Remap"), Scratch->Outputs.FindChecked(TEXT("Y")), FString(TEXT("Remap")));
	if (!TestEqual(TEXT("One SDK"), Scratch->Features.SDKs.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("SDK is driven by Blend"), Scratch->Features.SDKs[0].Input, FString(TEXT("Blend")));

	const FRigMapperScriptGraphEditResult Occupied = FRigMapperGraphService::Connect(Definition, Link(TEXT("A"), TEXT("Remap"), 0));
	TestFalse(TEXT("Occupied SDK pin rejects without replace"), Occupied.bSucceeded);
	TestTrue(TEXT("Occupied reject names the occupant"), Occupied.Status.Contains(TEXT("Blend")));

	TestTrue(TEXT("Replace occupied pin"), FRigMapperGraphService::Connect(Definition, Link(TEXT("A"), TEXT("Remap"), 0, true)).bSucceeded);
	Graph->ApplyToDefinition(Scratch);
	TestEqual(TEXT("Replaced SDK driver is A"), Scratch->Features.SDKs[0].Input, FString(TEXT("A")));

	const FRigMapperScriptNodeList Nodes = FRigMapperDefinitionService::ListNodes(Definition, FString());
	TestTrue(TEXT("ListNodes sees the unsaved graph"), Nodes.bFromEditorGraph);
	TestEqual(TEXT("Four authoring nodes"), Nodes.Nodes.Num(), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperGraphEditSafetyTest,
	"RigMapper.GraphEdit.Safety",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperGraphEditSafetyTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::GraphEdit;
	UTransactor* PreviousTrans = GEditor ? GEditor->Trans.Get() : nullptr;
	UTransBuffer* PrivateUndo = NewObject<UTransBuffer>();
	PrivateUndo->Initialize(4 * 1024 * 1024);
	if (GEditor)
	{
		GEditor->Trans = PrivateUndo;
	}
	ON_SCOPE_EXIT
	{
		if (GEditor)
		{
			GEditor->Trans = PreviousTrans;
		}
	};
	URigMapperDefinition* Definition = MakeEmptyDefinition();
	if (!TestTrue(TEXT("Add input"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Input, TEXT("A"))).bSucceeded)
		|| !TestTrue(TEXT("Add weighted sum"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::WeightedSum, TEXT("Blend"))).bSucceeded)
		|| !TestTrue(TEXT("Add SDK"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::SDK, TEXT("Remap"))).bSucceeded)
		|| !TestTrue(TEXT("Connect A to Blend"), FRigMapperGraphService::Connect(Definition, Link(TEXT("A"), TEXT("Blend"), 0)).bSucceeded)
		|| !TestTrue(TEXT("Connect Blend to Remap"), FRigMapperGraphService::Connect(Definition, Link(TEXT("Blend"), TEXT("Remap"), 0)).bSucceeded))
	{
		return false;
	}

	URigMapperDefinitionEditorGraph* GraphBefore = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition);
	if (!TestNotNull(TEXT("Graph is initialized"), GraphBefore))
	{
		return false;
	}
	URigMapperDefinitionEditorGraphNode* BlendNode = GraphBefore->FindFeatureNodeByName(TEXT("Blend"));
	if (!TestNotNull(TEXT("Blend node exists"), BlendNode))
	{
		return false;
	}
	const int32 BlendPinCount = BlendNode->GetInputPins().Num();
	const FRigMapperScriptGraphEditResult Cycle = FRigMapperGraphService::Connect(Definition, Link(TEXT("Remap"), TEXT("Blend"), INDEX_NONE));
	TestFalse(TEXT("A cycle is rejected"), Cycle.bSucceeded);
	TestTrue(TEXT("Cycle error names the problem"), Cycle.Status.Contains(TEXT("cycle")));
	TestEqual(TEXT("A rejected append leaves pins unchanged"), BlendNode->GetInputPins().Num(), BlendPinCount);

	const FRigMapperScriptGraphEditResult BadDestination = FRigMapperGraphService::Connect(Definition, Link(TEXT("Blend"), TEXT("A"), INDEX_NONE));
	TestFalse(TEXT("An input destination is rejected"), BadDestination.bSucceeded);
	TestEqual(TEXT("A rejected destination leaves pins unchanged"), BlendNode->GetInputPins().Num(), BlendPinCount);

	const FRigMapperScriptGraphEditResult Duplicate = FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Input, TEXT("A")));
	TestFalse(TEXT("Duplicate names are rejected"), Duplicate.bSucceeded);

	TestTrue(TEXT("Rename"), FRigMapperGraphService::RenameNode(Definition, TEXT("A"), TEXT("Source")).bSucceeded);
	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition);
	TestNotNull(TEXT("Renamed node is findable"), Graph->FindFeatureNodeByName(TEXT("Source")));
	TestNull(TEXT("Old name is gone"), Graph->FindFeatureNodeByName(TEXT("A")));
	URigMapperDefinition* Scratch = NewObject<URigMapperDefinition>();
	Graph->ApplyToDefinition(Scratch);
	TestTrue(TEXT("WeightedSum references the new name"), Scratch->Features.WeightedSums[0].Inputs.Contains(TEXT("Source")));

	FRigMapperScriptWeightedInput BadWeighted;
	BadWeighted.Name = TEXT("Missing");
	BadWeighted.Weight = 1.0;
	const int32 BlendPinsBeforeBad = Graph->FindFeatureNodeByName(TEXT("Blend"))->GetInputPins().Num();
	const uint32 NodesBeforeBadWeightedSum = Graph->Nodes.Num();
	UTransBuffer* UndoBuffer = GEditor ? PrivateUndo : nullptr;
	const int32 UndoQueueBeforeWeightedSum = UndoBuffer ? UndoBuffer->GetQueueLength() : 0;
	const FRigMapperScriptGraphEditResult BadWeightedSum = FRigMapperGraphService::SetWeightedSum(Definition, TEXT("Blend"), { BadWeighted }, false, FRigMapperFeatureRange());
	TestFalse(TEXT("A missing WeightedSum driver is rejected"), BadWeightedSum.bSucceeded);
	TestEqual(TEXT("Rejected WeightedSum did not change pins"), Graph->FindFeatureNodeByName(TEXT("Blend"))->GetInputPins().Num(), BlendPinsBeforeBad);
	TestEqual(TEXT("Rejected WeightedSum did not change graph nodes"), Graph->Nodes.Num(), static_cast<int32>(NodesBeforeBadWeightedSum));
	if (UndoBuffer)
	{
		TestEqual(TEXT("Rejected WeightedSum created no undo entry"), UndoBuffer->GetQueueLength(), UndoQueueBeforeWeightedSum);
	}
	URigMapperDefinition* AfterReject = NewObject<URigMapperDefinition>();
	Graph->ApplyToDefinition(AfterReject);
	if (!TestEqual(TEXT("One WeightedSum"), AfterReject->Features.WeightedSums.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("Rejected WeightedSum did not drop the existing link"), AfterReject->Features.WeightedSums[0].Inputs.Contains(TEXT("Source")));

	if (!TestTrue(TEXT("Add MathOp"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::MathOp, TEXT("Math"))).bSucceeded))
	{
		return false;
	}
	URigMapperDefinitionEditorGraphNode_MathOp* MathNode = Cast<URigMapperDefinitionEditorGraphNode_MathOp>(Graph->FindFeatureNodeByName(TEXT("Math")));
	if (!TestNotNull(TEXT("Math node exists"), MathNode))
	{
		return false;
	}
	const int32 MathPinsBeforeBad = MathNode->GetInputPins().Num();
	const ERigMapperMathOperation MathOperationBeforeBad = MathNode->Operation;
	const int32 MathOperandsBeforeBad = MathNode->Inputs.Num();
	const int32 UndoQueueBeforeMath = UndoBuffer ? UndoBuffer->GetQueueLength() : 0;
	TArray<FRigMapperScriptMathOperand> BadOperands;
	FRigMapperScriptMathOperand BadOperand;
	BadOperand.NodeName = TEXT("Missing");
	BadOperands.Add(BadOperand);
	BadOperand = FRigMapperScriptMathOperand();
	BadOperand.NodeName = TEXT("");
	BadOperand.ConstantValue = 1.0;
	BadOperands.Add(BadOperand);
	const FRigMapperScriptGraphEditResult BadMath = FRigMapperGraphService::SetMathOp(Definition, TEXT("Math"), ERigMapperMathOperation::Multiply, BadOperands);
	TestFalse(TEXT("A missing MathOp operand node is rejected"), BadMath.bSucceeded);
	TestNotNull(TEXT("Rejected MathOp did not destroy the node"), Graph->FindFeatureNodeByName(TEXT("Math")));
	TestEqual(TEXT("Rejected MathOp did not change pins"), MathNode->GetInputPins().Num(), MathPinsBeforeBad);
	TestEqual(TEXT("Rejected MathOp did not change the operation"), MathNode->Operation, MathOperationBeforeBad);
	TestEqual(TEXT("Rejected MathOp did not change operands"), MathNode->Inputs.Num(), MathOperandsBeforeBad);
	if (UndoBuffer)
	{
		TestEqual(TEXT("Rejected MathOp created no undo entry"), UndoBuffer->GetQueueLength(), UndoQueueBeforeMath);
	}

	const double NaN = std::numeric_limits<double>::quiet_NaN();
	const int32 NodesBeforeBadArguments = Graph->Nodes.Num();
	FRigMapperScriptNodeSpec BadPosition = Spec(ERigMapperFeatureType::Input, TEXT("Placed"));
	BadPosition.bHasPosition = true;
	BadPosition.PositionX = NaN;
	TestFalse(TEXT("A non-finite AddNode position is rejected"), FRigMapperGraphService::AddNode(Definition, BadPosition).bSucceeded);
	BadPosition.PositionX = 0.0;
	BadPosition.PositionY = static_cast<double>(MAX_int32);
	TestFalse(TEXT("MAX_int32 is rejected (it rounds past int32 as float)"), FRigMapperGraphService::AddNode(Definition, BadPosition).bSucceeded);
	BadPosition.PositionY = 16777217.0;
	TestFalse(TEXT("Just past the float-exact bound is rejected"), FRigMapperGraphService::AddNode(Definition, BadPosition).bSucceeded);
	TestFalse(TEXT("SetNodePosition shares the bound"), FRigMapperGraphService::SetNodePosition(Definition, TEXT("Math"), 0.0, 16777217.0).bSucceeded);
	TestEqual(TEXT("Rejected AddNode positions create no node"), Graph->Nodes.Num(), NodesBeforeBadArguments);

	TArray<FRigMapperScriptMathOperand> TooManyOperands;
	TooManyOperands.AddDefaulted(2);
	TestFalse(TEXT("A unary MathOp rejects a second operand"),
		FRigMapperGraphService::SetMathOp(Definition, TEXT("Math"), ERigMapperMathOperation::Abs, TooManyOperands).bSucceeded);
	TestEqual(TEXT("Rejected MathOp arity did not change operands"), MathNode->Inputs.Num(), MathOperandsBeforeBad);

	FRigMapperScriptWeightedInput SourceWeight;
	SourceWeight.Name = TEXT("Source");
	SourceWeight.Weight = 1.0;
	FRigMapperFeatureRange NaNRange;
	NaNRange.bHasLowerBound = true;
	NaNRange.LowerBound = NaN;
	NaNRange.bHasUpperBound = true;
	NaNRange.UpperBound = 1.0;
	TestFalse(TEXT("A non-finite WeightedSum range is rejected"),
		FRigMapperGraphService::SetWeightedSum(Definition, TEXT("Blend"), { SourceWeight }, true, NaNRange).bSucceeded);

	const int32 BeforeRemove = Graph->Nodes.Num();
	TestTrue(TEXT("Remove SDK"), FRigMapperGraphService::RemoveNode(Definition, TEXT("Remap")).bSucceeded);
	TestEqual(TEXT("One node was removed"), Graph->Nodes.Num(), BeforeRemove - 1);
	TestNull(TEXT("Removed node is gone from the map"), Graph->FindFeatureNodeByName(TEXT("Remap")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperGraphEditUndoTest,
	"RigMapper.GraphEdit.Undo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperGraphEditUndoTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::GraphEdit;
	if (!GEditor || GEditor->IsTransactionActive())
	{
		AddWarning(TEXT("SKIPPED isolated graph-edit undo: an idle editor is required."));
		return true;
	}
	UTransactor* Previous = GEditor->Trans;
	UTransBuffer* Buffer = NewObject<UTransBuffer>();
	Buffer->Initialize(4 * 1024 * 1024);
	GEditor->Trans = Buffer;
	ON_SCOPE_EXIT
	{
		GEditor->Trans = Previous;
	};

	URigMapperDefinition* Definition = MakeEmptyDefinition();
	TestTrue(TEXT("Add input"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Input, TEXT("A"))).bSucceeded);
	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition);
	const int32 AfterAdd = Graph->Nodes.Num();
	TestEqual(TEXT("The add is exactly one undo entry"), Buffer->GetQueueLength(), 1);
	TestTrue(TEXT("Undo the add"), Buffer->Undo());
	TestNull(TEXT("Undo removes the node lookup"), Graph->FindFeatureNodeByName(TEXT("A")));
	TestTrue(TEXT("Undo removes the node"), Graph->Nodes.Num() < AfterAdd);
	TestTrue(TEXT("Redo the add"), Buffer->Redo());
	TestNotNull(TEXT("Redo restores the node lookup"), Graph->FindFeatureNodeByName(TEXT("A")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperGraphEditNodeOnlyUndoTest,
	"RigMapper.GraphEdit.NodeOnlyUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperGraphEditNodeOnlyUndoTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::GraphEdit;
	if (!GEditor || GEditor->IsTransactionActive())
	{
		AddWarning(TEXT("SKIPPED node-only undo: an idle editor is required."));
		return true;
	}
	UTransactor* Previous = GEditor->Trans;
	UTransBuffer* Buffer = NewObject<UTransBuffer>();
	Buffer->Initialize(4 * 1024 * 1024);
	GEditor->Trans = Buffer;
	ON_SCOPE_EXIT
	{
		GEditor->Trans = Previous;
	};

	// Start from a graph built from (and in sync with) its definition, with no editor open.
	URigMapperDefinition* Definition = MakeEmptyDefinition();
	Definition->Inputs.Add(TEXT("A"));
	FRigMapperWsFeature Blend;
	Blend.Name = TEXT("Blend");
	Blend.Inputs.Add(TEXT("A"), 1.0);
	Definition->Features.WeightedSums.Add(Blend);
	Definition->Outputs.Add(TEXT("Y"), TEXT("Blend"));
	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::GetOrCreateInitializedGraph(Definition, false);
	if (!TestNotNull(TEXT("Graph created"), Graph) || !TestFalse(TEXT("A rebuilt graph starts in sync"), Graph->IsDefinitionOutOfSync()))
	{
		return false;
	}

	TestTrue(TEXT("Rename A"), FRigMapperGraphService::RenameNode(Definition, TEXT("A"), TEXT("Renamed")).bSucceeded);
	TestTrue(TEXT("Rename marks unapplied edits"), Graph->IsDefinitionOutOfSync());
	TestTrue(TEXT("Undo the rename"), Buffer->Undo());
	URigMapperDefinitionEditorGraphNode* Restored = Graph->FindFeatureNodeByName(TEXT("A"));
	if (TestNotNull(TEXT("Undo restores the old name's lookup"), Restored))
	{
		TestEqual(TEXT("The looked-up node carries the old name"), Restored->NodeName, FString(TEXT("A")));
	}
	TestNull(TEXT("Undo drops the new name's lookup"), Graph->FindFeatureNodeByName(TEXT("Renamed")));
	TestFalse(TEXT("Undoing the rename clears unapplied edits"), Graph->IsDefinitionOutOfSync());

	FRigMapperScriptWeightedInput Half;
	Half.Name = TEXT("A");
	Half.Weight = 0.5;
	TestTrue(TEXT("Set WeightedSum"), FRigMapperGraphService::SetWeightedSum(Definition, TEXT("Blend"), { Half }, false, FRigMapperFeatureRange()).bSucceeded);
	TestTrue(TEXT("SetWeightedSum marks unapplied edits"), Graph->IsDefinitionOutOfSync());
	TestTrue(TEXT("Undo the WeightedSum edit"), Buffer->Undo());
	TestFalse(TEXT("Undoing the WeightedSum edit clears unapplied edits"), Graph->IsDefinitionOutOfSync());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperGraphEditRemovedPinsDropLinksTest,
	"RigMapper.GraphEdit.RemovedPinsDropLinks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperGraphEditRemovedPinsDropLinksTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::GraphEdit;
	// Shrinking a bulk-set node removes trailing pins; their former drivers must not keep stale links.
	// (UEdGraphNode::RemovePin breaks links via UEdGraphPin::MarkAsGarbage -> DestroyImpl(true).)
	URigMapperDefinition* Definition = MakeEmptyDefinition();
	for (const TCHAR* Name : { TEXT("A"), TEXT("B"), TEXT("C") })
	{
		if (!TestTrue(TEXT("Add input"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Input, Name)).bSucceeded))
		{
			return false;
		}
	}
	if (!TestTrue(TEXT("Add weighted sum"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::WeightedSum, TEXT("Blend"))).bSucceeded)
		|| !TestTrue(TEXT("Add math op"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::MathOp, TEXT("Total"))).bSucceeded))
	{
		return false;
	}
	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition);
	if (!TestNotNull(TEXT("Graph is initialized"), Graph))
	{
		return false;
	}
	const URigMapperDefinitionEditorGraphNode* B = Graph->FindFeatureNodeByName(TEXT("B"));
	const URigMapperDefinitionEditorGraphNode* C = Graph->FindFeatureNodeByName(TEXT("C"));
	if (!TestNotNull(TEXT("B exists"), B) || !TestNotNull(TEXT("C exists"), C))
	{
		return false;
	}

	FRigMapperScriptWeightedInput WeightA;
	WeightA.Name = TEXT("A");
	WeightA.Weight = 1.0;
	FRigMapperScriptWeightedInput WeightB;
	WeightB.Name = TEXT("B");
	WeightB.Weight = 1.0;
	TestTrue(TEXT("WeightedSum with two inputs"),
		FRigMapperGraphService::SetWeightedSum(Definition, TEXT("Blend"), { WeightA, WeightB }, false, FRigMapperFeatureRange()).bSucceeded);
	TestEqual(TEXT("B drives the WeightedSum"), B->GetOutputPin()->LinkedTo.Num(), 1);
	TestTrue(TEXT("Shrink the WeightedSum"),
		FRigMapperGraphService::SetWeightedSum(Definition, TEXT("Blend"), { WeightA }, false, FRigMapperFeatureRange()).bSucceeded);
	TestEqual(TEXT("A removed WeightedSum pin leaves no link on its former driver"), B->GetOutputPin()->LinkedTo.Num(), 0);

	TArray<FRigMapperScriptMathOperand> Operands;
	for (const TCHAR* Name : { TEXT("A"), TEXT("B"), TEXT("C") })
	{
		Operands.AddDefaulted_GetRef().NodeName = Name;
	}
	TestTrue(TEXT("MathOp with three operands"),
		FRigMapperGraphService::SetMathOp(Definition, TEXT("Total"), ERigMapperMathOperation::Sum, Operands).bSucceeded);
	TestEqual(TEXT("C drives the MathOp"), C->GetOutputPin()->LinkedTo.Num(), 1);
	Operands.Pop();
	TestTrue(TEXT("Shrink the MathOp"),
		FRigMapperGraphService::SetMathOp(Definition, TEXT("Total"), ERigMapperMathOperation::Sum, Operands).bSucceeded);
	TestEqual(TEXT("A removed MathOp pin leaves no link on its former driver"), C->GetOutputPin()->LinkedTo.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperGraphEditRepeatedDriversTest,
	"RigMapper.GraphEdit.RepeatedDrivers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperGraphEditRepeatedDriversTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::GraphEdit;
	UTransactor* PreviousTrans = GEditor ? GEditor->Trans.Get() : nullptr;
	UTransBuffer* PrivateUndo = NewObject<UTransBuffer>();
	PrivateUndo->Initialize(4 * 1024 * 1024);
	if (GEditor)
	{
		GEditor->Trans = PrivateUndo;
	}
	ON_SCOPE_EXIT
	{
		if (GEditor)
		{
			GEditor->Trans = PreviousTrans;
		}
	};
	URigMapperDefinition* Definition = MakeEmptyDefinition();
	if (!TestTrue(TEXT("Add input"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Input, TEXT("A"))).bSucceeded)
		|| !TestTrue(TEXT("Add multiply"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Multiply, TEXT("Square"))).bSucceeded)
		|| !TestTrue(TEXT("Add weighted sum"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::WeightedSum, TEXT("Blend"))).bSucceeded)
		|| !TestTrue(TEXT("Add SDK"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::SDK, TEXT("Remap"))).bSucceeded))
	{
		return false;
	}

	// Multiply inputs are an ordered array; A x A is a valid square.
	TestTrue(TEXT("Append A to Square"), FRigMapperGraphService::Connect(Definition, Link(TEXT("A"), TEXT("Square"))).bSucceeded);
	TestTrue(TEXT("Append A to Square again"), FRigMapperGraphService::Connect(Definition, Link(TEXT("A"), TEXT("Square"))).bSucceeded);
	// WeightedSum inputs are name-keyed; a repeated append is a no-op.
	TestTrue(TEXT("Append A to Blend"), FRigMapperGraphService::Connect(Definition, Link(TEXT("A"), TEXT("Blend"))).bSucceeded);
	const FRigMapperScriptGraphEditResult RepeatedWs = FRigMapperGraphService::Connect(Definition, Link(TEXT("A"), TEXT("Blend")));
	TestTrue(TEXT("Repeated WeightedSum append succeeds"), RepeatedWs.bSucceeded);
	TestTrue(TEXT("Repeated WeightedSum append reports the existing link"), RepeatedWs.Status.Contains(TEXT("Already connected")));

	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition);
	if (!TestNotNull(TEXT("Graph is initialized"), Graph))
	{
		return false;
	}
	URigMapperDefinition* Scratch = NewObject<URigMapperDefinition>();
	Graph->ApplyToDefinition(Scratch);
	if (TestEqual(TEXT("One Multiply"), Scratch->Features.Multiply.Num(), 1))
	{
		TestEqual(TEXT("Square multiplies A by A"), Scratch->Features.Multiply[0].Inputs, TArray<FString>({ TEXT("A"), TEXT("A") }));
	}
	if (TestEqual(TEXT("One WeightedSum"), Scratch->Features.WeightedSums.Num(), 1))
	{
		TestEqual(TEXT("Blend has A once"), Scratch->Features.WeightedSums[0].Inputs.Num(), 1);
	}

	// SDK validation requires strictly increasing In values, not tolerance-separated ones.
	TArray<FRigMapperSdkKey> CloseKeys;
	CloseKeys.Add({ 0.0, 0.0 });
	CloseKeys.Add({ 1.0e-9, 1.0 });
	TestTrue(TEXT("Closely spaced distinct SDK keys are accepted"), FRigMapperGraphService::SetSdkKeys(Definition, TEXT("Remap"), CloseKeys).bSucceeded);
	TArray<FRigMapperSdkKey> RepeatedKeys;
	RepeatedKeys.Add({ 0.5, 0.0 });
	RepeatedKeys.Add({ 0.0, 0.0 });
	RepeatedKeys.Add({ 0.5, 1.0 });
	TestFalse(TEXT("An exactly repeated SDK In value is rejected"), FRigMapperGraphService::SetSdkKeys(Definition, TEXT("Remap"), RepeatedKeys).bSucceeded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperGraphEditRenameKeepsInputIndexTest,
	"RigMapper.GraphEdit.RenameKeepsInputIndex",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperGraphEditRenameKeepsInputIndexTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::GraphEdit;
	UTransactor* PreviousTrans = GEditor ? GEditor->Trans.Get() : nullptr;
	UTransBuffer* PrivateUndo = NewObject<UTransBuffer>();
	PrivateUndo->Initialize(4 * 1024 * 1024);
	if (GEditor)
	{
		GEditor->Trans = PrivateUndo;
	}
	ON_SCOPE_EXIT
	{
		if (GEditor)
		{
			GEditor->Trans = PreviousTrans;
		}
	};
	// Y is driven by B, so output-first traversal reaches B before A; the runtime index of each input
	// is its array position and must survive a rename of A.
	URigMapperDefinition* Definition = MakeEmptyDefinition();
	Definition->Inputs = { TEXT("A"), TEXT("B") };
	Definition->Outputs.Add(TEXT("Y"), TEXT("B"));
	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::GetOrCreateInitializedGraph(Definition);
	if (!TestNotNull(TEXT("Graph is created"), Graph))
	{
		return false;
	}
	URigMapperDefinition* Scratch = NewObject<URigMapperDefinition>();
	Graph->ApplyToDefinition(Scratch);
	TestEqual(TEXT("The built graph keeps the definition input order"), Scratch->Inputs, TArray<FString>({ TEXT("A"), TEXT("B") }));

	TestTrue(TEXT("Rename A"), FRigMapperGraphService::RenameNode(Definition, TEXT("A"), TEXT("RenamedA")).bSucceeded);
	Graph->ApplyToDefinition(Scratch);
	TestEqual(TEXT("The renamed input keeps index 0 and B keeps index 1"), Scratch->Inputs,
		TArray<FString>({ TEXT("RenamedA"), TEXT("B") }));

	TestTrue(TEXT("Add input C"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Input, TEXT("C"))).bSucceeded);
	Graph->ApplyToDefinition(Scratch);
	TestEqual(TEXT("A new input is appended"), Scratch->Inputs, TArray<FString>({ TEXT("RenamedA"), TEXT("B"), TEXT("C") }));

	// Applying to the asset and rebuilding from it must reproduce the same order.
	Graph->ApplyToDefinition();
	Graph->RebuildGraph();
	Graph->ApplyToDefinition(Scratch);
	TestEqual(TEXT("A rebuilt graph keeps the applied order"), Scratch->Inputs, TArray<FString>({ TEXT("RenamedA"), TEXT("B"), TEXT("C") }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperGraphEditLegacyInputOrderTest,
	"RigMapper.GraphEdit.LegacyInputOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperGraphEditLegacyInputOrderTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::GraphEdit;
	UTransactor* PreviousTrans = GEditor ? GEditor->Trans.Get() : nullptr;
	UTransBuffer* PrivateUndo = NewObject<UTransBuffer>();
	PrivateUndo->Initialize(4 * 1024 * 1024);
	if (GEditor)
	{
		GEditor->Trans = PrivateUndo;
	}
	ON_SCOPE_EXIT
	{
		if (GEditor)
		{
			GEditor->Trans = PreviousTrans;
		}
	};
	URigMapperDefinition* Definition = MakeEmptyDefinition();
	Definition->Inputs = { TEXT("A"), TEXT("B") };
	Definition->Outputs.Add(TEXT("Y"), TEXT("B"));
	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::GetOrCreateInitializedGraph(Definition);
	if (!TestNotNull(TEXT("Graph is created"), Graph))
	{
		return false;
	}
	// Simulate a graph saved before inputs were constructed first: B's node ahead of A's.
	const int32 IndexA = Graph->Nodes.IndexOfByKey(Graph->FindFeatureNodeByName(TEXT("A")));
	const int32 IndexB = Graph->Nodes.IndexOfByKey(Graph->FindFeatureNodeByName(TEXT("B")));
	if (!TestTrue(TEXT("Both input nodes exist"), IndexA != INDEX_NONE && IndexB != INDEX_NONE))
	{
		return false;
	}
	Graph->Nodes.Swap(IndexA, IndexB);
	URigMapperDefinition* Scratch = NewObject<URigMapperDefinition>();
	Graph->ApplyToDefinition(Scratch);
	TestEqual(TEXT("The simulated legacy graph compiles inputs out of order"), Scratch->Inputs, TArray<FString>({ TEXT("B"), TEXT("A") }));

	TestEqual(TEXT("Re-acquiring the graph keeps the same object"), UE::RigMapper::EditorGraph::GetOrCreateInitializedGraph(Definition), Graph);
	Graph->ApplyToDefinition(Scratch);
	TestEqual(TEXT("Re-acquiring an in-sync graph restores definition input order"), Scratch->Inputs, TArray<FString>({ TEXT("A"), TEXT("B") }));

	TestTrue(TEXT("Rename A"), FRigMapperGraphService::RenameNode(Definition, TEXT("A"), TEXT("RenamedA")).bSucceeded);
	Graph->ApplyToDefinition(Scratch);
	TestEqual(TEXT("Renaming after normalization keeps indices"), Scratch->Inputs, TArray<FString>({ TEXT("RenamedA"), TEXT("B") }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperGraphEditRejectedEditKeepsPackageCleanTest,
	"RigMapper.GraphEdit.RejectedEditKeepsPackageClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperGraphEditRejectedEditKeepsPackageCleanTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::GraphEdit;
	// The transient package is never dirtied, so a real (unsaved) package is needed to observe the flag.
	const FString PackageName = FString::Printf(TEXT("/Temp/RigMapperGraphEditClean_%s"), *FGuid::NewGuid().ToString());
	UPackage* Package = CreatePackage(*PackageName);
	URigMapperDefinition* Definition = NewObject<URigMapperDefinition>(Package, TEXT("Definition"), RF_Public | RF_Standalone | RF_Transactional);
	ON_SCOPE_EXIT
	{
		Definition->ClearFlags(RF_Public | RF_Standalone);
		Definition->MarkAsGarbage();
		Package->MarkAsGarbage();
	};
	Definition->Inputs.Add(TEXT("A"));
	Package->SetDirtyFlag(false);

	const FRigMapperScriptGraphEditResult Rejected = FRigMapperGraphService::RemoveNode(Definition, TEXT("Missing"));
	TestFalse(TEXT("Removing a missing node is rejected"), Rejected.bSucceeded);
	TestNotNull(TEXT("The rejected edit still prepared an editor graph"), UE::RigMapper::EditorGraph::FindInitializedGraph(Definition));
	TestFalse(TEXT("A rejected edit does not dirty the package"), Package->IsDirty());

	TestTrue(TEXT("Add input"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Input, TEXT("B"))).bSucceeded);
	TestTrue(TEXT("A committed edit dirties the package"), Package->IsDirty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperGraphEditExternalDefinitionChangeTest,
	"RigMapper.GraphEdit.ExternalDefinitionChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperGraphEditExternalDefinitionChangeTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::GraphEdit;
	const FString PackageName = FString::Printf(TEXT("/Temp/RigMapperGraphEditExternal_%s"), *FGuid::NewGuid().ToString());
	UPackage* Package = CreatePackage(*PackageName);
	URigMapperDefinition* Definition = NewObject<URigMapperDefinition>(Package, TEXT("Definition"), RF_Public | RF_Standalone | RF_Transactional);
	ON_SCOPE_EXIT
	{
		Definition->ClearFlags(RF_Public | RF_Standalone);
		Definition->MarkAsGarbage();
		Package->MarkAsGarbage();
	};
	Definition->Inputs.Add(TEXT("A"));
	Definition->Outputs.Add(TEXT("Y"), TEXT("A"));
	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::GetOrCreateInitializedGraph(Definition, false);
	if (!TestNotNull(TEXT("Graph created"), Graph))
	{
		return false;
	}
	Package->SetDirtyFlag(false);

	// A bake or JSON import changes the definition while no editor is open to resync the graph.
	Definition->Outputs.Add(TEXT("Z"), TEXT("A"));
	const FRigMapperScriptNodeList Synced = FRigMapperDefinitionService::ListNodes(Definition, FString());
	TestTrue(TEXT("Reads come from the editor graph"), Synced.bFromEditorGraph);
	TestTrue(TEXT("An in-sync graph adopts the external output"), HasNode(Synced, TEXT("Z")));
	TestFalse(TEXT("Adopting the change leaves no unapplied edits"), Graph->IsDefinitionOutOfSync());
	TestFalse(TEXT("Adopting the change does not dirty the package"), Package->IsDirty());

	TestTrue(TEXT("Add input"), FRigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Input, TEXT("B"))).bSucceeded);
	Definition->Outputs.Add(TEXT("W"), TEXT("A"));
	const FRigMapperScriptNodeList Kept = FRigMapperDefinitionService::ListNodes(Definition, FString());
	TestTrue(TEXT("A graph with unapplied edits keeps them"), HasNode(Kept, TEXT("B")));
	TestFalse(TEXT("A graph with unapplied edits does not adopt the external output"), HasNode(Kept, TEXT("W")));
	TestTrue(TEXT("The conflict stays visible"), FRigMapperDefinitionService::GetDocument(Definition).bInSyncConflict);
	return true;
}

#endif
