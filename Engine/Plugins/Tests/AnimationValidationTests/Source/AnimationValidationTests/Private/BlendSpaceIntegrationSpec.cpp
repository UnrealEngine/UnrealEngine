// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlendSpaceIntegrationSpec.h"

#include "AnimGraphNode_AimOffsetLookAt.h"
#include "AnimGraphNode_BlendSpaceEvaluator.h"
#include "AnimGraphNode_BlendSpaceGraph.h"
#include "AnimGraphNode_BlendSpacePlayer.h"
#include "AnimGraphNode_BlendSpaceSampleResult.h"
#include "AnimGraphNode_RotationOffsetBlendSpace.h"
#include "AnimGraphNode_RotationOffsetBlendSpaceGraph.h"
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_SequencePlayer.h"
#include "AnimGraphNodeConversion.h"
#include "Animation/AimOffsetBlendSpace.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/BlendSpace1D.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetData.h"
#include "BlendSpaceAnalysis.h"
#include "BlendSpaceController.h"
#include "BlendSpaceGraph.h"
#include "BlendSpaceScriptingLibrary.h"
#include "BlueprintActionDatabase.h"
#include "BlueprintNodeSpawner.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "Editor.h"
#include "Math/Vector.h"
#include "ScopedTransaction.h"
#include "TestHandles/AnimationAssetTestHandle.h"
#include "TestHandles/SkeletonTestHandle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BlendSpaceIntegrationSpec)

using namespace UE::AnimationValidation::Tests;

namespace UE::AnimationValidation::Tests::BlendSpaceIntegration
{
	static const UAnimSequenceBase* SampleGraphSequence(const UEdGraph& Graph)
	{
		for (const UEdGraphNode* Node : Graph.Nodes)
		{
			if (const UAnimGraphNode_SequencePlayer* Player = Cast<UAnimGraphNode_SequencePlayer>(Node))
			{
				return Player->Node.GetSequence();
			}
		}

		return nullptr;
	}

	template<typename NodeType>
	static int32 CountNodes(const UEdGraph& Graph)
	{
		int32 Count = 0;
		for (const UEdGraphNode* Node : Graph.Nodes)
		{
			if (Node && Node->IsA<NodeType>())
			{
				++Count;
			}
		}

		return Count;
	}

	static UBlendSpace& InnerBlendSpace(const UAnimGraphNode_BlendSpaceGraphBase& Node)
	{
		return *Node.GetBlendSpaceGraph()->BlendSpace;
	}
}

FText UAnimationValidationSpec_BlendSpaceIntegration::GetDisplayName_Implementation() const
{
	return FText::AsCultureInvariant(TEXT("BlendSpace.Integration"));
}

FString UAnimationValidationSpec_BlendSpaceIntegration::GetTags_Implementation() const
{
	return TEXT("[AnimationValidation][BlendSpace][Integration]");
}

void UAnimationValidationSpec_BlendSpaceIntegration::Define()
{
	using namespace UE::AnimationValidation::Tests::BlendSpaceIntegration;

	const FAnimSequenceHandle SequenceA = Shared::TestSequence(FName("A"));
	const FAnimSequenceHandle SequenceB = Shared::TestSequence(FName("B"));

	BeforeEach([this, SequenceA, SequenceB]()
	{
		SetupSpec(FName("LogBlendSpaceController"));
		Fixture = MakeUnique<AnimBlueprint::FFixture>(Shared::TestSkeleton());
		Source = Fixture->Add<UBlendSpace>(TEXT("BS_Source"), &Shared::TestSkeleton());
		Source.Sample(SequenceA, FVector(0.0, 0.0, 0.0))
			.Sample(SequenceB, FVector(100.0, 0.0, 0.0))
			.Rebuild();
	});

	AfterEach([this]()
	{
		TeardownSpec();
		Fixture.Reset();
		Source = FBlendSpaceHandle();
	});

	Describe(TEXT("Converting a blend space player node to a blend space graph node"), [this, SequenceA, SequenceB]()
	{
		It(TEXT("replaces the node with one sample graph per sample, each playing the sample's animation"), [this, SequenceA, SequenceB]()
		{
			UAnimGraphNode_BlendSpacePlayer& Player = Fixture->Blueprint.AddNode<UAnimGraphNode_BlendSpacePlayer>([this](UAnimGraphNode_BlendSpacePlayer& Node)
			{
				Node.Node.SetBlendSpace(Source);
			});

			UAnimGraphNode_BlendSpaceGraph* Converted = UE::AnimGraph::ConvertToBlendSpaceGraph(Player);

			UEdGraph& AnimGraph = Fixture->Blueprint.AnimGraph();
			AssertTrue(TEXT("the conversion returns the new node"), Converted != nullptr);
			AssertEqual_Int(TEXT("no blend space player is left"), CountNodes<UAnimGraphNode_BlendSpacePlayer>(AnimGraph), 0);
			AssertEqual_Int(TEXT("one blend space graph node is in the graph"), CountNodes<UAnimGraphNode_BlendSpaceGraph>(AnimGraph), 1);
			if (Converted)
			{
				AssertEqual_Int(TEXT("the inner blend space has the source's samples"), InnerBlendSpace(*Converted).GetNumberOfBlendSamples(), 2);
				AssertEqual_Int(TEXT("one sample graph per sample"), Converted->GetGraphs().Num(), 2);
				if (Converted->GetGraphs().Num() == 2)
				{
					AssertTrue(TEXT("the first sample graph plays the first animation"), SampleGraphSequence(*Converted->GetGraphs()[0]) == SequenceA.Get());
					AssertTrue(TEXT("the second sample graph plays the second animation"), SampleGraphSequence(*Converted->GetGraphs()[1]) == SequenceB.Get());
				}
			}
			AssertTrue(TEXT("the blueprint compiles"), Fixture->Blueprint.Compile());
		});

		It(TEXT("keeps the link of the pose output"), [this]()
		{
			UAnimGraphNode_BlendSpacePlayer& Player = Fixture->Blueprint.AddNode<UAnimGraphNode_BlendSpacePlayer>([this](UAnimGraphNode_BlendSpacePlayer& Node)
			{
				Node.Node.SetBlendSpace(Source);
			});

			TArray<UAnimGraphNode_Root*> Roots;
			Fixture->Blueprint.AnimGraph().GetNodesOfClass(Roots);
			UEdGraphPin* Result = Roots.Num() == 1 ? Roots[0]->FindPin(TEXT("Result"), EGPD_Input) : nullptr;
			AssertTrue(TEXT("the graph has one root with a result pin"), Result != nullptr);
			if (Result)
			{
				Player.FindPinChecked(TEXT("Pose"), EGPD_Output)->MakeLinkTo(Result);

				UAnimGraphNode_BlendSpaceGraph* Converted = UE::AnimGraph::ConvertToBlendSpaceGraph(Player);
				const bool bLinked = Converted && Result->LinkedTo.Num() == 1 && Result->LinkedTo[0]->GetOwningNode() == Converted;
				AssertTrue(TEXT("the root's result links to the new node"), bLinked);
			}
		});

		It(TEXT("is undone as one step"), [this]()
		{
			Fixture->Blueprint.AddNode<UAnimGraphNode_BlendSpacePlayer>([this](UAnimGraphNode_BlendSpacePlayer& Node)
			{
				Node.Node.SetBlendSpace(Source);
			});

			UEdGraph& AnimGraph = Fixture->Blueprint.AnimGraph();
			{
				const FScopedTransaction Transaction(FText::AsCultureInvariant(TEXT("Convert to Blend Space Graph")));
				TArray<UAnimGraphNode_BlendSpacePlayer*> Players;
				AnimGraph.GetNodesOfClass(Players);
				UE::AnimGraph::ConvertToBlendSpaceGraph(*Players[0]);
			}

			AssertTrue(TEXT("undo succeeds"), GEditor->UndoTransaction());
			AssertEqual_Int(TEXT("the blend space player is back"), CountNodes<UAnimGraphNode_BlendSpacePlayer>(AnimGraph), 1);
			AssertEqual_Int(TEXT("the blend space graph node is gone"), CountNodes<UAnimGraphNode_BlendSpaceGraph>(AnimGraph), 0);
		});
	});

	Describe(TEXT("Converting an aim offset look-at node to a simple aim offset"), [this]()
	{
		It(TEXT("keeps the Alpha input"), [this]()
		{
			const UClass* AimOffsetClass = UAimOffsetBlendSpace::StaticClass();
			FBlendSpaceHandle AimOffset = Fixture->Add<UBlendSpace>(AimOffsetClass, TEXT("AO_Source"), &Shared::TestSkeleton());
			UAnimGraphNode_AimOffsetLookAt& LookAt = Fixture->Blueprint.AddNode<UAnimGraphNode_AimOffsetLookAt>([&AimOffset](UAnimGraphNode_AimOffsetLookAt& Node)
			{
				Node.Node.SetBlendSpace(AimOffset.Get());
			});
			LookAt.FindPinChecked(TEXT("Alpha"))->DefaultValue = TEXT("0.5");

			UAnimGraphNode_RotationOffsetBlendSpace* Converted = UE::AnimGraph::ConvertToAimOffsetSimple(LookAt);

			const UEdGraphPin* Alpha = Converted ? Converted->FindPin(TEXT("Alpha")) : nullptr;
			AssertTrue(TEXT("the simple aim offset has an Alpha pin"), Alpha != nullptr);
			AssertEqual_String(TEXT("the Alpha input carries over"), Alpha ? Alpha->DefaultValue : FString(), TEXT("0.5"));
		});
	});

	Describe(TEXT("A blend space graph node after an edit of its inner blend space"), [this, SequenceA, SequenceB]()
	{
		const auto AddGraphNode = [this]() -> UAnimGraphNode_BlendSpaceGraph&
		{
			return Fixture->Blueprint.AddNode<UAnimGraphNode_BlendSpaceGraph>([this](UAnimGraphNode_BlendSpaceGraph& Node)
			{
				Node.SetupFromAsset(FAssetData(Source.Get()), false);
			});
		};

		It(TEXT("adds a sample graph that plays the added animation"), [this, AddGraphNode, SequenceA]()
		{
			UAnimGraphNode_BlendSpaceGraph& Node = AddGraphNode();
			const int32 Added = UBlendSpaceScriptingLibrary::GetController(&InnerBlendSpace(Node))->AddAnimationSample(SequenceA, FVector(50.0, 0.0, 0.0));

			AssertEqual_Int(TEXT("the new sample index"), Added, 2);
			AssertEqual_Int(TEXT("one sample graph per sample"), Node.GetGraphs().Num(), InnerBlendSpace(Node).GetNumberOfBlendSamples());
			const bool bPlays = Node.GetGraphs().IsValidIndex(2) && SampleGraphSequence(*Node.GetGraphs()[2]) == SequenceA.Get();
			AssertTrue(TEXT("the new sample graph plays the added animation"), bPlays);
			AssertTrue(TEXT("the blueprint compiles"), Fixture->Blueprint.Compile());
		});

		It(TEXT("adds a duplicate sample graph that plays the source sample's animation"), [this, AddGraphNode, SequenceB]()
		{
			UAnimGraphNode_BlendSpaceGraph& Node = AddGraphNode();
			const int32 Added = UBlendSpaceScriptingLibrary::GetController(&InnerBlendSpace(Node))->DuplicateSample(1, FVector(50.0, 0.0, 0.0));

			AssertEqual_Int(TEXT("the duplicate's index"), Added, 2);
			AssertEqual_Int(TEXT("one sample graph per sample"), Node.GetGraphs().Num(), InnerBlendSpace(Node).GetNumberOfBlendSamples());
			const bool bPlays = Node.GetGraphs().IsValidIndex(2) && SampleGraphSequence(*Node.GetGraphs()[2]) == SequenceB.Get();
			AssertTrue(TEXT("the duplicate's sample graph plays the source sample's animation"), bPlays);
			AssertTrue(TEXT("the blueprint compiles"), Fixture->Blueprint.Compile());
		});

		It(TEXT("plays the new animation in the sample graph of a replaced sample"), [this, AddGraphNode, SequenceA]()
		{
			UAnimGraphNode_BlendSpaceGraph& Node = AddGraphNode();
			const bool bReplaced = UBlendSpaceScriptingLibrary::GetController(&InnerBlendSpace(Node))->ReplaceSampleAnimation(1, SequenceA);

			AssertTrue(TEXT("ReplaceSampleAnimation succeeds"), bReplaced);
			const bool bPlays = Node.GetGraphs().IsValidIndex(1) && SampleGraphSequence(*Node.GetGraphs()[1]) == SequenceA.Get();
			AssertTrue(TEXT("the sample graph plays the new animation"), bPlays);
			AssertTrue(TEXT("the blueprint compiles"), Fixture->Blueprint.Compile());
		});

		It(TEXT("removes the sample graph of a removed sample"), [this, AddGraphNode, SequenceB]()
		{
			UAnimGraphNode_BlendSpaceGraph& Node = AddGraphNode();
			const bool bRemoved = UBlendSpaceScriptingLibrary::GetController(&InnerBlendSpace(Node))->RemoveSample(0);

			AssertTrue(TEXT("RemoveSample succeeds"), bRemoved);
			AssertEqual_Int(TEXT("one sample graph is left"), Node.GetGraphs().Num(), 1);
			const bool bPlays = Node.GetGraphs().Num() == 1 && SampleGraphSequence(*Node.GetGraphs()[0]) == SequenceB.Get();
			AssertTrue(TEXT("the remaining sample graph plays the remaining sample's animation"), bPlays);
			AssertTrue(TEXT("the blueprint compiles"), Fixture->Blueprint.Compile());
		});

		It(TEXT("restores the sample graphs with the samples on undo and redo"), [this, AddGraphNode, SequenceA]()
		{
			UAnimGraphNode_BlendSpaceGraph& Node = AddGraphNode();
			UBlendSpaceScriptingLibrary::GetController(&InnerBlendSpace(Node))->ReplaceSampleAnimation(1, SequenceA);

			AssertTrue(TEXT("undo succeeds"), GEditor->UndoTransaction());
			AssertEqual_Int(TEXT("one sample graph per sample after the undo"), Node.GetGraphs().Num(), InnerBlendSpace(Node).GetNumberOfBlendSamples());
			AssertTrue(TEXT("redo succeeds"), GEditor->RedoTransaction());
			const bool bPlays = Node.GetGraphs().IsValidIndex(1) && SampleGraphSequence(*Node.GetGraphs()[1]) == SequenceA.Get();
			AssertTrue(TEXT("the sample graph plays the new animation after the redo"), bPlays);
			AssertTrue(TEXT("the blueprint compiles"), Fixture->Blueprint.Compile());
		});
	});

	Describe(TEXT("Converting the other blend space and aim offset nodes"), [this, SequenceA, SequenceB]()
	{
		It(TEXT("turns a blend space player into an evaluator of the same blend space, and back"), [this]()
		{
			UAnimGraphNode_BlendSpacePlayer& Player = Fixture->Blueprint.AddNode<UAnimGraphNode_BlendSpacePlayer>([this](UAnimGraphNode_BlendSpacePlayer& Node)
			{
				Node.Node.SetBlendSpace(Source);
			});

			UAnimGraphNode_BlendSpaceEvaluator* Evaluator = UE::AnimGraph::ConvertToBlendSpaceEvaluator(Player);
			AssertTrue(TEXT("the evaluator plays the source blend space"), Evaluator && Evaluator->Node.GetBlendSpace() == Source.Get());

			UAnimGraphNode_BlendSpacePlayer* Restored = Evaluator ? UE::AnimGraph::ConvertToBlendSpacePlayer(*Evaluator) : nullptr;
			AssertTrue(TEXT("the player plays the source blend space again"), Restored && Restored->Node.GetBlendSpace() == Source.Get());

			UEdGraph& AnimGraph = Fixture->Blueprint.AnimGraph();
			AssertEqual_Int(TEXT("one blend space node is left"), CountNodes<UAnimGraphNode_BlendSpacePlayer>(AnimGraph) + CountNodes<UAnimGraphNode_BlendSpaceEvaluator>(AnimGraph), 1);
			AssertTrue(TEXT("the blueprint compiles"), Fixture->Blueprint.Compile());
		});

		It(TEXT("converts a 1D blend space player into a 1D blend space graph node with one sample graph per sample"), [this, SequenceA, SequenceB]()
		{
			const UClass* OneDimensionalClass = UBlendSpace1D::StaticClass();
			FBlendSpaceHandle OneDimensional = Fixture->Add<UBlendSpace>(OneDimensionalClass, TEXT("BS1D_Source"), &Shared::TestSkeleton());
			OneDimensional.Sample(SequenceA, FVector(0.0, 0.0, 0.0))
				.Sample(SequenceB, FVector(100.0, 0.0, 0.0))
				.Rebuild();

			UAnimGraphNode_BlendSpacePlayer& Player = Fixture->Blueprint.AddNode<UAnimGraphNode_BlendSpacePlayer>([&OneDimensional](UAnimGraphNode_BlendSpacePlayer& Node)
			{
				Node.Node.SetBlendSpace(OneDimensional);
			});

			UAnimGraphNode_BlendSpaceGraph* Converted = UE::AnimGraph::ConvertToBlendSpaceGraph(Player);
			AssertTrue(TEXT("the inner blend space is one-dimensional"), Converted && InnerBlendSpace(*Converted).IsA<UBlendSpace1D>());
			AssertEqual_Int(TEXT("one sample graph per sample"), Converted ? Converted->GetGraphs().Num() : 0, 2);
			AssertTrue(TEXT("the blueprint compiles"), Fixture->Blueprint.Compile());
		});

		It(TEXT("carries the sync group into an aim offset graph node"), [this]()
		{
			const UClass* AimOffsetClass = UAimOffsetBlendSpace::StaticClass();
			FBlendSpaceHandle AimOffset = Fixture->Add<UBlendSpace>(AimOffsetClass, TEXT("AO_Source"), &Shared::TestSkeleton());
			UAnimGraphNode_RotationOffsetBlendSpace& AimOffsetNode = Fixture->Blueprint.AddNode<UAnimGraphNode_RotationOffsetBlendSpace>([&AimOffset](UAnimGraphNode_RotationOffsetBlendSpace& Node)
			{
				Node.Node.SetBlendSpace(AimOffset);
				Node.Node.SetGroupName(FName("Locomotion"));
				Node.Node.SetGroupMethod(EAnimSyncMethod::SyncGroup);
			});

			UAnimGraphNode_RotationOffsetBlendSpaceGraph* Converted = UE::AnimGraph::ConvertToAimOffsetGraph(AimOffsetNode);
			AssertTrue(TEXT("the conversion returns the new node"), Converted != nullptr);
			AssertEqual_Name(TEXT("the graph node joins the same sync group"), Converted ? Converted->GetSyncGroupName() : NAME_None, FName("Locomotion"));
		});

		It(TEXT("keeps the Alpha input when an aim offset becomes a look-at"), [this]()
		{
			const UClass* AimOffsetClass = UAimOffsetBlendSpace::StaticClass();
			FBlendSpaceHandle AimOffset = Fixture->Add<UBlendSpace>(AimOffsetClass, TEXT("AO_Source"), &Shared::TestSkeleton());
			UAnimGraphNode_RotationOffsetBlendSpace& AimOffsetNode = Fixture->Blueprint.AddNode<UAnimGraphNode_RotationOffsetBlendSpace>([&AimOffset](UAnimGraphNode_RotationOffsetBlendSpace& Node)
			{
				Node.Node.SetBlendSpace(AimOffset);
			});
			AimOffsetNode.FindPinChecked(TEXT("Alpha"))->DefaultValue = TEXT("0.5");

			UAnimGraphNode_AimOffsetLookAt* Converted = UE::AnimGraph::ConvertToAimOffsetLookAt(AimOffsetNode);

			const UEdGraphPin* Alpha = Converted ? Converted->FindPin(TEXT("Alpha")) : nullptr;
			AssertEqual_String(TEXT("the Alpha input carries over"), Alpha ? Alpha->DefaultValue : FString(), TEXT("0.5"));
		});
	});

	Describe(TEXT("Placing a blend space graph node"), [this, SequenceA, SequenceB]()
	{
		It(TEXT("is undone as one step with its graphs, as the graph editor's node menu places it"), [this]()
		{
			// The node menu's class entry for blend spaces: the spawner the action database registers under the asset class
			const UBlueprintNodeSpawner* Spawner = []() -> const UBlueprintNodeSpawner*
			{
				if (const FBlueprintActionDatabase::FActionList* Actions = FBlueprintActionDatabase::Get().GetAllActions().Find(UBlendSpace::StaticClass()))
				{
					for (const TObjectPtr<UBlueprintNodeSpawner>& Candidate : *Actions)
					{
						if (Candidate && Candidate->NodeClass == UAnimGraphNode_BlendSpaceGraph::StaticClass())
						{
							return Candidate;
						}
					}
				}
				return nullptr;
			}();
			AssertTrue(TEXT("the action database offers a blend space graph node for blend spaces"), Spawner != nullptr);

			if (Spawner)
			{
				UEdGraph& AnimGraph = Fixture->Blueprint.AnimGraph();
				const int32 SubGraphsBefore = AnimGraph.SubGraphs.Num();
				{
					const FScopedTransaction Transaction(FText::AsCultureInvariant(TEXT("Add Node")));
					Spawner->Invoke(&AnimGraph, IBlueprintNodeBinder::FBindingSet(), FVector2D(0.0, 0.0));
				}
				AssertEqual_Int(TEXT("the node is placed"), CountNodes<UAnimGraphNode_BlendSpaceGraph>(AnimGraph), 1);

				AssertTrue(TEXT("undo succeeds"), GEditor->UndoTransaction());
				AssertEqual_Int(TEXT("the node is gone"), CountNodes<UAnimGraphNode_BlendSpaceGraph>(AnimGraph), 0);
				AssertEqual_Int(TEXT("its graphs are gone"), AnimGraph.SubGraphs.Num(), SubGraphsBefore);
			}
		});

		It(TEXT("holds a 1D blend space graph node inside a sample graph of a 2D one"), [this, SequenceA, SequenceB]()
		{
			const UClass* OneDimensionalClass = UBlendSpace1D::StaticClass();
			FBlendSpaceHandle OneDimensional = Fixture->Add<UBlendSpace>(OneDimensionalClass, TEXT("BS1D_Source"), &Shared::TestSkeleton());
			OneDimensional.Sample(SequenceA, FVector(0.0, 0.0, 0.0))
				.Sample(SequenceB, FVector(100.0, 0.0, 0.0))
				.Rebuild();

			UAnimGraphNode_BlendSpaceGraph& Outer = Fixture->Blueprint.AddNode<UAnimGraphNode_BlendSpaceGraph>([this](UAnimGraphNode_BlendSpaceGraph& Node)
			{
				Node.SetupFromAsset(FAssetData(Source.Get()), false);
			});
			UEdGraph& SampleGraph = *Outer.GetGraphs()[0];

			FGraphNodeCreator<UAnimGraphNode_BlendSpaceGraph> NodeCreator(SampleGraph);
			UAnimGraphNode_BlendSpaceGraph* Nested = NodeCreator.CreateNode();
			Nested->SetupFromAsset(FAssetData(OneDimensional.Get()), false);
			NodeCreator.Finalize();

			TArray<UAnimGraphNode_BlendSpaceSampleResult*> Results;
			SampleGraph.GetNodesOfClass(Results);
			UEdGraphPin* Result = Results.Num() == 1 ? Results[0]->FindPin(TEXT("Result"), EGPD_Input) : nullptr;
			AssertTrue(TEXT("the sample graph has one result"), Result != nullptr);
			if (Result)
			{
				Result->BreakAllPinLinks();
				Nested->FindPinChecked(TEXT("Pose"), EGPD_Output)->MakeLinkTo(Result);
			}

			AssertEqual_Int(TEXT("the nested node has one sample graph per 1D sample"), Nested->GetGraphs().Num(), 2);
			AssertTrue(TEXT("the blueprint compiles"), Fixture->Blueprint.Compile());
		});
	});

	Describe(TEXT("Validating the skeleton of a blend space whose samples use a compatible skeleton"), [this]()
	{
		It(TEXT("leaves the sample's sequence on its own skeleton"), [this]()
		{
			FSkeletonHandle SkeletonA = Fixture->Add<USkeleton>(TEXT("SK_A"));
			SkeletonA.SingleBone();
			FSkeletonHandle SkeletonB = Fixture->Add<USkeleton>(TEXT("SK_B"));
			SkeletonB.SingleBone();
			SkeletonA->AddCompatibleSkeleton(SkeletonB);

			FAnimSequenceHandle Sequence = Fixture->Add<UAnimSequence>(TEXT("Seq_OnB"), SkeletonB.Get());
			FBlendSpaceHandle Space = Fixture->Add<UBlendSpace>(TEXT("BS_OnA"), SkeletonA.Get());
			Space.AppendSample(Sequence, FVector(0.0, 0.0, 0.0)).Rebuild();

			// A stale skeleton GUID is what a load sees after the skeleton changed; ValidateSkeleton then conforms the asset
			FAnimationAssetHandle(Space.Get()).SkeletonGuid().Invalidate();
			Space->ValidateSkeleton();

			AssertTrue(TEXT("the blend space stays on its skeleton"), Space->GetSkeleton() == SkeletonA.Get());
			AssertTrue(TEXT("the sample's sequence keeps its compatible skeleton"), Sequence->GetSkeleton() == SkeletonB.Get());
		});
	});

	Describe(TEXT("Analysing a sample's sequence for its blend space"), [this]()
	{
		// One second animation at 30Hz, with root moving on X-axis
		const FName RootBone("root");
		const auto MakeRootTrack = [](const double Distance)
		{
			TArray<FTransform> Keys;
			for (int32 Key = 0; Key <= 30; ++Key)
			{
				Keys.Add(FTransform(FVector(Distance * Key / 30.0, 0.0, 0.0)));
			}
			return Keys;
		};

		const auto MakeProperties = [this, RootBone]()
		{
			ULinearAnalysisProperties* Properties = NewObject<ULinearAnalysisProperties>(Source.Get());
			Properties->BoneSocket = FBoneSocketTarget(RootBone);
			Properties->FunctionAxis = EAnalysisLinearAxis::PlusX;
			return Properties;
		};

		It(TEXT("measures the velocity of a moving root"), [this, RootBone, MakeRootTrack, MakeProperties]()
		{
			const FAnimSequenceHandle Moving = Fixture->Add<UAnimSequence>(TEXT("Seq_Moving"), &Shared::TestSkeleton(), 30).BoneTrack(RootBone, MakeRootTrack(300.0));

			FVector Velocity = FVector::ZeroVector;
			AssertTrue(TEXT("the analysis succeeds"), BlendSpaceAnalysis::CalculateVelocity(Velocity, *Source, MakeProperties(), *Moving, 1.0f));
			AssertTrue(TEXT("the velocity is 300 units per second along X"), Velocity.Equals(FVector(300.0, 0.0, 0.0), 0.01));
		});

		It(TEXT("measures no velocity for an in-place sequence"), [this, RootBone, MakeRootTrack, MakeProperties]()
		{
			const FAnimSequenceHandle InPlace = Fixture->Add<UAnimSequence>(TEXT("Seq_InPlace"), &Shared::TestSkeleton(), 30).BoneTrack(RootBone, MakeRootTrack(0.0));

			FVector Velocity(1.0, 1.0, 1.0);
			AssertTrue(TEXT("the analysis succeeds"), BlendSpaceAnalysis::CalculateVelocity(Velocity, *Source, MakeProperties(), *InPlace, 1.0f));
			AssertTrue(TEXT("the velocity is zero"), Velocity.IsNearlyZero(0.01));
		});

		It(TEXT("scales the velocity by the sample's rate scale"), [this, RootBone, MakeRootTrack, MakeProperties]()
		{
			const FAnimSequenceHandle Moving = Fixture->Add<UAnimSequence>(TEXT("Seq_Moving"), &Shared::TestSkeleton(), 30).BoneTrack(RootBone, MakeRootTrack(300.0));

			FVector Velocity = FVector::ZeroVector;
			BlendSpaceAnalysis::CalculateVelocity(Velocity, *Source, MakeProperties(), *Moving, 2.0f);
			AssertTrue(TEXT("twice the rate is twice the velocity"), Velocity.Equals(FVector(600.0, 0.0, 0.0), 0.01));
		});

		It(TEXT("averages the root position over the analysed keys"), [this, RootBone, MakeRootTrack, MakeProperties]()
		{
			const FAnimSequenceHandle Moving = Fixture->Add<UAnimSequence>(TEXT("Seq_Moving"), &Shared::TestSkeleton(), 30).BoneTrack(RootBone, MakeRootTrack(300.0));

			FVector Position = FVector::ZeroVector;
			AssertTrue(TEXT("the analysis succeeds"), BlendSpaceAnalysis::CalculatePosition(Position, *Source, MakeProperties(), *Moving, 1.0f));
			AssertTrue(TEXT("the average position is halfway"), Position.Equals(FVector(150.0, 0.0, 0.0), 0.01));
		});

		It(TEXT("gives the same result when the sample is analysed again"), [this, RootBone, MakeRootTrack, MakeProperties]()
		{
			const FAnimSequenceHandle Moving = Fixture->Add<UAnimSequence>(TEXT("Seq_Moving"), &Shared::TestSkeleton(), 30).BoneTrack(RootBone, MakeRootTrack(300.0));
			ULinearAnalysisProperties* Properties = MakeProperties();

			FVector First = FVector::ZeroVector;
			FVector Second = FVector::ZeroVector;
			BlendSpaceAnalysis::CalculateDeltaPosition(First, *Source, Properties, *Moving, 1.0f);
			BlendSpaceAnalysis::CalculateDeltaPosition(Second, *Source, Properties, *Moving, 1.0f);
			AssertTrue(TEXT("the first analysis moves the root 300 units"), First.Equals(FVector(300.0, 0.0, 0.0), 0.01));
			AssertTrue(TEXT("the second analysis matches the first"), Second.Equals(First, UE_KINDA_SMALL_NUMBER));
		});
	});
}
