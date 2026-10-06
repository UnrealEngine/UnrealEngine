// Copyright Epic Games, Inc. All Rights Reserved.

#include "CrossRig/RigMapperPoseMappingService.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Misc/AutomationTest.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraph.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraphNode.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::RigMapper::PoseMapping::Tests
{
	static void AddChannel(FRigMapperAuthoringSide& Side, const FString& Name, double Neutral = 0.0, double Weight = 1.0)
	{
		FRigMapperAuthoringChannel& Channel = Side.Channels.AddDefaulted_GetRef();
		Channel.Name = Name;
		Channel.bIncluded = true;
		Channel.MixerWeight = Weight;
		Side.Neutral.SetValue(Name, Neutral);
	}

	static FRigMapperPoseAuthoringSession MakeSession(bool bTwoInputs = false)
	{
		FRigMapperPoseAuthoringSession Session;
		AddChannel(Session.Source, TEXT("A"));
		if (bTwoInputs)
		{
			AddChannel(Session.Source, TEXT("B"));
		}
		AddChannel(Session.Target, TEXT("Y"));
		return Session;
	}

	static void AddExample(FRigMapperPoseAuthoringSession& Session, double A, double B, double Y)
	{
		FRigMapperPosePair& Pair = Session.Examples.AddDefaulted_GetRef();
		Pair.Source.SetValue(TEXT("A"), A);
		Pair.Source.SetValue(TEXT("B"), B);
		Pair.TargetReference.SetValue(TEXT("Y"), Y);
	}

	/** Never reset or consume the interactive editor's transaction history. */
	struct FPrivateUndoBuffer
	{
		UTransactor* Previous;
		UTransBuffer* Buffer;
		FPrivateUndoBuffer()
			: Previous(GEditor->Trans)
			, Buffer(NewObject<UTransBuffer>())
		{
			Buffer->Initialize(4 * 1024 * 1024);
			GEditor->Trans = Buffer;
		}
		~FPrivateUndoBuffer()
		{
			GEditor->Trans = Previous;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperPoseMappingFitTest, "RigMapper.PoseMapping.Fitting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperPoseMappingFitTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::PoseMapping::Tests;
	FString Error;
	FRigMapperPoseMappingProposal Proposal;
	FRigMapperPoseAuthoringSession Session = MakeSession();
	AddChannel(Session.Target, TEXT("Z"));
	AddExample(Session, 1.0, 0.0, 2.0);
	Session.Examples[0].TargetReference.SetValue(TEXT("Z"), -3.0);
	AddExample(Session, 2.0, 0.0, -1.0);
	if (!TestTrue(TEXT("One source maps to multiple targets with nonmonotonic keys"),
		FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("One SDK per target"), Proposal.Features.SDKs.Num(), 2);
	TestEqual(TEXT("Missing target excluded only for that target"), Proposal.Features.SDKs[1].Keys.Num(), 2);
	TestEqual(TEXT("Explicit zero neutral retained"), Proposal.Features.SDKs[0].Keys[0].Out, 0.0);
	TestEqual(TEXT("SDK names use type prefix, mapping label, From, then the output"),
		Proposal.Features.SDKs[0].Name, FString(TEXT("sdk:Pose_mapping_From_Y")));
	TestEqual(TEXT("A sibling SDK is named from its own output, not a _N suffix"),
		Proposal.Features.SDKs[1].Name, FString(TEXT("sdk:Pose_mapping_From_Z")));
	const FGuid SentinelGroup = FGuid::NewGuid();
	Proposal.GroupId = SentinelGroup;
	AddExample(Session, 1.0, 0.0, 9.0);
	TestFalse(TEXT("Equal input with unequal outputs is contradictory"), FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error));
	TestEqual(TEXT("Failure preserves caller proposal"), Proposal.GroupId, SentinelGroup);

	Session = MakeSession(true);
	AddExample(Session, 1.0, 1.0, 1.0);
	TestFalse(TEXT("One example cannot identify two independent sources"), FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error));
	AddExample(Session, 2.0, 2.0, 2.0);
	TestFalse(TEXT("Collinear examples remain rank deficient"), FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error));
	Session = MakeSession(true);
	Session.Source.Neutral.SetValue(TEXT("A"), 2.0);
	Session.Source.Neutral.SetValue(TEXT("B"), 3.0);
	Session.Target.Neutral.SetValue(TEXT("Y"), 5.0);
	AddExample(Session, 3.0, 3.0, 7.0);
	AddExample(Session, 2.0, 4.0, 2.0);
	if (!TestTrue(TEXT("Full-rank delta fit"), FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error)))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("Signed A coefficient"), FMath::IsNearlyEqual(Proposal.Features.WeightedSums[0].Inputs.FindChecked(TEXT("A")), 2.0));
	TestTrue(TEXT("Signed B coefficient"), FMath::IsNearlyEqual(Proposal.Features.WeightedSums[0].Inputs.FindChecked(TEXT("B")), -3.0));
	TestTrue(TEXT("Affine offset preserves nonzero neutral"), FMath::IsNearlyEqual(Proposal.Features.MathOps[0].Inputs[1].ConstantValue, 10.0));
	TestFalse(TEXT("No sample-derived lower clamp"), Proposal.Features.WeightedSums[0].Range.bHasLowerBound);
	Session.Examples[1].Source.Values.RemoveAt(1);
	TestFalse(TEXT("Missing source does not become zero"), FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error));

	Session = MakeSession(true);
	Session.Rule = ERigMapperAuthoringRule::CombinedExpression;
	Session.Source.Channels[0].MixerWeight = 2.0;
	Session.Source.Channels[1].MixerWeight = -1.0;
	AddExample(Session, 1.0, 1.0, 3.0);
	if (!TestTrue(TEXT("Explicit expression fits underdetermined pair"), FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("Single shared mixer"), Proposal.Features.WeightedSums.Num(), 1);
	TestEqual(TEXT("Mixer name is type prefix plus mapping label"),
		Proposal.Features.WeightedSums[0].Name, FString(TEXT("ws:Pose_mapping")));
	TestEqual(TEXT("SDK after a mixer is named from the output it drives"),
		Proposal.Features.SDKs[0].Name, FString(TEXT("sdk:Pose_mapping_From_Y")));
	TestEqual(TEXT("Authored coefficient used"), Proposal.Features.WeightedSums[0].Inputs.FindChecked(TEXT("B")), -1.0);
	TestEqual(TEXT("Absolute mix coordinate"), Proposal.Features.SDKs[0].Keys[1].In, 1.0);
	AddExample(Session, 2.0, 3.0, 9.0);
	TestFalse(TEXT("Contradictory mixture rejected"), FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error));
	Session.Source.Channels[0].MixerWeight = 0.0;
	Session.Source.Channels[1].MixerWeight = 0.0;
	TestFalse(TEXT("All-zero mix rejected"), FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error));
	Session = MakeSession();
	AddChannel(Session.Source, TEXT("a"));
	TestFalse(TEXT("Case-colliding declared channels rejected"), FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error));

	Session = MakeSession();
	AddChannel(Session.Target, TEXT("MissingTarget"));
	AddExample(Session, 1.0, 0.0, 2.0);
	TestFalse(TEXT("A target included after examples cannot emit a 1-key SDK"),
		FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error));
	TestTrue(TEXT("The 1-key failure names the missing target"), Error.Contains(TEXT("'MissingTarget'")));
	TestTrue(TEXT("The 1-key failure says how to recover"), Error.Contains(TEXT("include it before capturing")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperPoseMappingConsistencyTest, "RigMapper.PoseMapping.SampleConsistency",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperPoseMappingConsistencyTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::PoseMapping::Tests;
	FString Error;
	FRigMapperPoseMappingProposal Proposal;
	FRigMapperPoseAuthoringSession Session = MakeSession();
	AddExample(Session, 1.0, 0.0, 2.0);
	if (!TestTrue(TEXT("Baseline proposal built"), FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error)))
	{
		AddError(Error);
		return false;
	}
	const FGuid OriginalGroup = Proposal.GroupId;
	const FString OriginalSummary = Proposal.Summary;
	URigMapperDefinition* Scratch = NewObject<URigMapperDefinition>();
	const TFunction<uint32()> ProposalHash = [&Proposal, Scratch]()
	{
		Scratch->Inputs = Proposal.Inputs;
		Scratch->Features = Proposal.Features;
		Scratch->Outputs = Proposal.Outputs;
		return Scratch->ComputeContentHash();
	};
	const uint32 OriginalHash = ProposalHash();
	const TFunction<void(const TCHAR*, const TCHAR*, const TCHAR*)> ExpectRejected =
		[this, &Session, &Proposal, &Error, &ProposalHash, &OriginalGroup, &OriginalSummary, OriginalHash](
		const TCHAR* Description, const TCHAR* FirstSample, const TCHAR* SecondSample)
	{
		TestFalse(Description, FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error));
		TestTrue(TEXT("Diagnostic names target"), Error.Contains(TEXT("'Y'")));
		TestTrue(TEXT("Diagnostic names first sample"), Error.Contains(FirstSample));
		TestTrue(TEXT("Diagnostic names second sample"), Error.Contains(SecondSample));
		TestEqual(TEXT("Failure preserves proposal group"), Proposal.GroupId, OriginalGroup);
		TestEqual(TEXT("Failure preserves proposal summary"), Proposal.Summary, OriginalSummary);
		TestEqual(TEXT("Failure preserves all proposal primitives"), ProposalHash(), OriginalHash);
	};

	Session = MakeSession(true);
	AddExample(Session, 1.0, 0.0, 1.0);
	Session.Examples.Last().Label = TEXT("First pose");
	AddExample(Session, 1.0, 0.0, 3.0);
	Session.Examples.Last().Label = TEXT("Conflicting pose");
	AddExample(Session, 0.0, 1.0, 1.0);
	ExpectRejected(TEXT("Full-rank contradictory rows must not be averaged"), TEXT("First pose"), TEXT("Conflicting pose"));
	Session.Examples[1].Source.SetValue(TEXT("A"), 1.00000001);
	ExpectRejected(TEXT("Independent inputs colliding after float conversion rejected"), TEXT("example 1"), TEXT("example 2"));
	Session.Examples[1].Source.SetValue(TEXT("A"), 0.0);
	ExpectRejected(TEXT("Sample at neutral cannot contradict neutral target"), TEXT("neutral"), TEXT("Conflicting pose"));

	Session = MakeSession();
	AddExample(Session, 1.0, 0.0, 1.0);
	AddExample(Session, 1.00000001, 0.0, 3.0);
	ExpectRejected(TEXT("Direct SDK rejects float-colliding coordinates"), TEXT("example 1"), TEXT("example 2"));
	Session.Examples[1].Source.SetValue(TEXT("A"), 0.0);
	ExpectRejected(TEXT("Direct SDK checks neutral contradictions"), TEXT("neutral"), TEXT("example 2"));

	Session = MakeSession(true);
	Session.Rule = ERigMapperAuthoringRule::CombinedExpression;
	AddExample(Session, 1.0, 0.0, 1.0);
	AddExample(Session, 0.0, 1.0, 3.0);
	ExpectRejected(TEXT("Equal mixed coordinates name both examples"), TEXT("example 1"), TEXT("example 2"));
	Session.Examples[1].Source.SetValue(TEXT("A"), 1.00000001);
	Session.Examples[1].Source.SetValue(TEXT("B"), 0.0);
	ExpectRejected(TEXT("Mixed rule checks runtime source vector collisions first"), TEXT("example 1"), TEXT("example 2"));

	Session = MakeSession();
	AddExample(Session, 1.0, 0.0, 1.0);
	AddExample(Session, 1.00000001, 0.0, 1.00000001);
	if (TestTrue(TEXT("Equal runtime inputs and targets are harmless duplicates"),
		FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error)))
	{
		TestEqual(TEXT("Duplicate SDK keys collapsed"), Proposal.Features.SDKs[0].Keys.Num(), 2);
		TestEqual(TEXT("Source key uses float precision"), Proposal.Features.SDKs[0].Keys.Last().In, 1.0);
		TestEqual(TEXT("Target key uses float precision"), Proposal.Features.SDKs[0].Keys.Last().Out, 1.0);
	}
	Session = MakeSession(true);
	AddExample(Session, 1.0, 0.0, 1.0);
	AddExample(Session, 1.0, 0.0, 1.0);
	AddExample(Session, 0.0, 1.0, 1.0);
	AddExample(Session, 0.0, 0.0, 0.0);
	TestTrue(TEXT("Consistent independent duplicates including neutral are accepted"),
		FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error));

	Session = MakeSession(true);
	Session.Rule = ERigMapperAuthoringRule::CombinedExpression;
	Session.Source.Channels[1].MixerWeight = 1.e-8;
	AddExample(Session, 1.0, 0.0, 1.0);
	AddExample(Session, 1.0, 1.0, 3.0);
	if (TestTrue(TEXT("Double mixer coordinates are not rounded to floats"),
		FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error)))
	{
		TestEqual(TEXT("Distinct mixed coordinates retained"), Proposal.Features.SDKs[0].Keys.Num(), 3);
		TestEqual(TEXT("Mixed coordinate retains double precision"), Proposal.Features.SDKs[0].Keys.Last().In, 1.0 + 1.e-8);
	}
	Session = MakeSession();
	AddExample(Session, 1.e100, 0.0, 1.0);
	TestFalse(TEXT("Finite double source outside float range rejected"),
		FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error));
	Session.Examples[0].Source.SetValue(TEXT("A"), 1.0);
	Session.Examples[0].TargetReference.SetValue(TEXT("Y"), 1.e100);
	TestFalse(TEXT("Finite double target outside float range rejected"),
		FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperPoseMappingGraphTest, "RigMapper.PoseMapping.GraphCommit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperPoseMappingGraphTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::PoseMapping::Tests;
	if (!GEditor || GEditor->IsTransactionActive())
	{
		AddWarning(TEXT("An idle editor is required for the isolated transaction test."));
		return true;
	}
	FPrivateUndoBuffer Undo;
	URigMapperDefinition* Definition = NewObject<URigMapperDefinition>();
	Definition->Inputs = { TEXT("A"), TEXT("Other") };
	Definition->Outputs.Add(TEXT("Y"), TEXT("Other"));
	Definition->Outputs.Add(TEXT("Unrelated"), TEXT("Other"));
	URigMapperDefinitionEditorGraph* Graph = NewObject<URigMapperDefinitionEditorGraph>(Definition, NAME_None, RF_Transactional);
	Graph->Initialize(Definition);
	Graph->RebuildGraph();
	Graph->CreateGraphNode(ERigMapperFeatureType::Output, nullptr, FVector2f(900.0f, 900.0f), false, TEXT("Unfinished"));
	URigMapperDefinitionEditorGraphNode* Unrelated = Graph->FindOutputNodeByName(TEXT("Unrelated"));
	Unrelated->NodePosX = 713;
	UEdGraphPin* UnrelatedPin = Unrelated->GetInputPins()[0];
	const uint32 SavedHash = Definition->ComputeContentHash();
	URigMapperDefinition* Scratch = NewObject<URigMapperDefinition>();
	Graph->ApplyToDefinition(Scratch);
	const uint32 BeforeHash = Scratch->ComputeContentHash();
	const int32 BeforeCount = Graph->Nodes.Num();
	FRigMapperPoseAuthoringSession Session = MakeSession();
	AddExample(Session, 1.0, 0.0, 2.0);
	FRigMapperPoseMappingProposal Proposal;
	FString Error;
	if (!TestTrue(TEXT("Proposal built"), FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error)))
	{
		AddError(Error);
		return false;
	}
	TestFalse(TEXT("Occupied output needs explicit approval"), FRigMapperPoseMappingService::ApplyProposal(Graph, Proposal, false, Error));
	TestEqual(TEXT("Rejected operation adds no nodes"), Graph->Nodes.Num(), BeforeCount);
	Graph->ApplyToDefinition(Scratch);
	TestEqual(TEXT("Rejected operation leaves graph unchanged"), Scratch->ComputeContentHash(), BeforeHash);
	if (!TestTrue(TEXT("Approved replacement applies"), FRigMapperPoseMappingService::ApplyProposal(Graph, Proposal, true, Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("Unsaved definition untouched"), Definition->ComputeContentHash(), SavedHash);
	TestTrue(TEXT("Unrelated pins preserved"), Unrelated->GetInputPins()[0] == UnrelatedPin);
	TestEqual(TEXT("Unrelated position preserved"), Unrelated->NodePosX, 713);
	TestNotNull(TEXT("Shared former driver preserved"), Graph->FindFeatureNodeByName(TEXT("Other")));
	Graph->ApplyToDefinition(Scratch);
	const uint32 AppliedHash = Scratch->ComputeContentHash();
	TestFalse(TEXT("Recommit rejected without duplicate nodes"), FRigMapperPoseMappingService::ApplyProposal(Graph, Proposal, true, Error));
	TestTrue(TEXT("Private transaction can undo"), Undo.Buffer->Undo());
	// Match toolkit PostUndo: graph maps are derived, deliberately not transactional.
	Graph->RebuildNodeMaps();
	Graph->RecomputeDefinitionOutOfSync();
	Graph->ApplyToDefinition(Scratch);
	TestEqual(TEXT("Undo restores exact compiled graph"), Scratch->ComputeContentHash(), BeforeHash);
	TestEqual(TEXT("Undo removes all generated nodes"), Graph->Nodes.Num(), BeforeCount);
	TestTrue(TEXT("Private transaction can redo"), Undo.Buffer->Redo());
	Graph->RebuildNodeMaps();
	Graph->RecomputeDefinitionOutOfSync();
	Graph->ApplyToDefinition(Scratch);
	TestEqual(TEXT("Redo restores applied graph"), Scratch->ComputeContentHash(), AppliedHash);
	URigMapperDefinitionEditorGraphNode* AppliedSdk = Graph->FindFeatureNodeByName(Proposal.Features.SDKs[0].Name);
	if (TestNotNull(TEXT("Redo restores generated name lookup"), AppliedSdk))
	{
		TestTrue(TEXT("Redo input-pin cache refers to serialized pins"), AppliedSdk->Pins.Contains(AppliedSdk->GetInputPins()[0]));
		TestTrue(TEXT("Redo output-pin cache refers to serialized pins"), AppliedSdk->Pins.Contains(AppliedSdk->GetOutputPin()));
	}
	Graph->ApplyToDefinition();
	Graph->SyncGraphFromDefinition();
	TestTrue(TEXT("Reopen after save preserves graph node identity"),
		Graph->FindFeatureNodeByName(Proposal.Features.SDKs[0].Name) == AppliedSdk);
	TestTrue(TEXT("Reopen preserves unrelated pin identity"), Unrelated->GetInputPins()[0] == UnrelatedPin);

	// A new group also needs a new label: names come from the label, so keeping 'Pose mapping'
	// would collide with the committed nodes and ApplyProposal would fail before any recheck.
	Session.GroupId = FGuid::NewGuid();
	Session.Label = TEXT("Recheck group");
	if (!TestTrue(TEXT("Another group can be proposed"), FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error)))
	{
		AddError(Error);
		return false;
	}
	TestFalse(TEXT("New group's names differ from the committed group"),
		Proposal.Features.SDKs[0].Name.Equals(TEXT("sdk:Pose_mapping_From_Y")));
	URigMapperDefinitionEditorGraphNode* Input = Graph->FindFeatureNodeByName(TEXT("A"));
	Input->SetupNode(TEXT("a"), ERigMapperFeatureType::Input);
	TestFalse(TEXT("Live edits after proposal are rechecked"), FRigMapperPoseMappingService::ApplyProposal(Graph, Proposal, true, Error));
	Input->SetupNode(TEXT("A"), ERigMapperFeatureType::Input);
	Proposal.Features.SDKs[0].Input = Proposal.Features.SDKs[0].Name;
	TestFalse(TEXT("Malformed cyclic proposal rejected"), FRigMapperPoseMappingService::ApplyProposal(Graph, Proposal, true, Error));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
