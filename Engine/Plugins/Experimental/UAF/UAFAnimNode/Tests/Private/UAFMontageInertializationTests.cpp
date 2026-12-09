// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"

#include "AlphaBlend.h"
#include "Animation/Skeleton.h"
#include "Misc/MemStack.h"
#include "ReferenceSkeleton.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonLabelBinding.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/AnimNodeCore/IUAFTransitionNode.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFDeadBlendTransitionNode.h"
#include "UAF/AnimNodes/UAFInertialBlendTransitionNode.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"
#include "UAF/AnimNodes/UAFReadPoseFromSnapshotNode.h"
#include "UAF/AnimNodes/Montage/UAFAnimNodeMontageTypes.h"
#include "UAF/AnimNodes/Montage/UAFMontageBlendTransitionNode.h"
#include "UAF/AnimNodes/Montage/UAFMontageDeadBlendTransitionNode.h"
#include "UAF/AnimNodes/Montage/UAFMontageInertialTransitionNode.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/AnimOps/UAFBlendTwoAnimOp.h"
#include "UAF/AnimOps/UAFExtrapolateTowardsPoseAnimOp.h"
#include "UAF/AnimOps/UAFRollingPoseBufferAnimOp.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "UAF/ValueRuntime/PoseValueBundleSnapshot.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Tests::MontageInertialization
{
	const FVector RootTranslationA(10.0, 0.0, 0.0);
	const FVector RootTranslationB(0.0, 20.0, 0.0);
	const FVector RootTranslationC(0.0, 0.0, 30.0);

	// An evaluator bound to a transient one bone skeleton
	struct FEvaluatorFixture
	{
		TStrongObjectPtr<USkeleton> Skeleton;
		TStrongObjectPtr<UAbstractSkeletonSetBinding> Binding;
		TStrongObjectPtr<UAbstractSkeletonLabelBinding> LabelBinding;
		TUniquePtr<FUAFAnimOpValueEvaluator> Evaluator;

		bool Setup()
		{
			Skeleton.Reset(NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient));
			{
				FReferenceSkeletonModifier Modifier(Skeleton.Get());
				Modifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
			}

			Binding.Reset(NewObject<UAbstractSkeletonSetBinding>(GetTransientPackage(), NAME_None, RF_Transient));
			if (!Binding->SetSkeleton(Skeleton.Get()))
			{
				return false;
			}

			LabelBinding.Reset(NewObject<UAbstractSkeletonLabelBinding>(GetTransientPackage(), NAME_None, RF_Transient));

			TOptional<FUAFAnimOpValueEvaluationContext> RootContext = FUAFAnimOpValueEvaluationContext::Create(Binding.Get(), LabelBinding.Get(), nullptr, NAME_None);
			if (!RootContext.IsSet())
			{
				return false;
			}

			Evaluator = MakeUnique<FUAFAnimOpValueEvaluator>(nullptr, MoveTemp(*RootContext), 0);
			return true;
		}

		FPoseValueBundleStack MakePose(const FVector& RootTranslation) const
		{
			FPoseValueBundleStack Pose(Evaluator->GetActiveNamedSet());
			Pose.InitPoseWithValueSpace(FValueSpace(EValueSpaceType::Local));

			TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Pose.FindBoneTransforms();
			REQUIRE(BoneTransforms != nullptr);
			REQUIRE(BoneTransforms->Num() == 1);

			FBoneTransformAnimationAttribute RootTransform;
			RootTransform.Value = FTransform(RootTranslation);
			BoneTransforms->SetValue(FAttributeSetIndex(0), RootTransform);
			return Pose;
		}

		void PushPose(const FVector& RootTranslation)
		{
			Evaluator->GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MakePose(RootTranslation)));
		}

		const UUAFAttributeSchema* GetSchema() const
		{
			return Evaluator->GetActiveNamedSet().GetAttributeSchema().Get();
		}

		// Reads a snapshot back the way a load pose op would for this evaluation
		FVector GetRootTranslation(const FPoseValueBundleSnapshot& Snapshot) const
		{
			const FPoseValueBundle* Pose = Snapshot.GetPose(GetSchema());
			REQUIRE(Pose != nullptr);
			return GetRootTranslation(*Pose);
		}

		static FVector GetRootTranslation(const FPoseValueBundle& Pose)
		{
			const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Pose.FindBoneTransforms();
			REQUIRE(BoneTransforms != nullptr);
			return BoneTransforms->GetValue(FAttributeSetIndex(0)).Value.GetTranslation();
		}
	};

	// Owns what UpdateGraph needs. Every update and every graph edit runs inside its own context,
	// since destroying a context is what releases the nodes queued for destruction.
	struct FGraphFixture
	{
		UObject* HostObject = nullptr;
		FUAFAssetInstance* VariablesOwner = nullptr;
		FUAFAnimNodeReferenceCollector GCReferences;

		FUAFAnimGraphUpdateContext MakeContext(float DeltaTime)
		{
			return FUAFAnimGraphUpdateContext(HostObject, VariablesOwner, GCReferences, DeltaTime);
		}

		void Update(FUAFAnimNode& Root, float DeltaTime)
		{
			FUAFAnimGraphUpdateContext Context = MakeContext(DeltaTime);
			UpdateGraph(Context, Root);
		}
	};

	// Releases the given nodes inside an update context when it goes out of scope.
	// A failed REQUIRE leaves the test early, and a node released outside an update context asserts.
	struct FScopedNodeRelease
	{
		FGraphFixture& Graph;
		TArray<FUAFAnimNodePtr*> Nodes;

		~FScopedNodeRelease()
		{
			FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
			for (FUAFAnimNodePtr* Node : Nodes)
			{
				*Node = nullptr;
			}
		}
	};

	FUAFMontageInertialTransitionNode& AsInertialTransition(const FUAFAnimNodePtr& Node)
	{
		FUAFMontageInertialTransitionNode* Transition = Cast<FUAFMontageInertialTransitionNode>(Node);
		REQUIRE(Transition != nullptr);
		return *Transition;
	}

	// Calls SetHistory, which is only open to subclasses
	class FInertialBlendTransitionWithHistory : public FUAFInertialBlendTransitionNode
	{
	public:
		FInertialBlendTransitionWithHistory(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr InSource, FUAFAnimNodePtr InTarget,
			const FPoseValueBundleSnapshot& InPrevSource, const FPoseValueBundleSnapshot* InPrevTarget)
			: FUAFInertialBlendTransitionNode(Context, InSource, InTarget, /*InDuration*/ 1.0f)
		{
			SetHistory(InPrevSource, InPrevTarget, /*InPoseDeltaTime*/ 0.033f);
		}
	};

	// Evaluates the node's post op on the given poses, pushed in order, and returns the root translation it leaves on the stack
	FVector EvaluatePostOp(FEvaluatorFixture& Fixture, FUAFAnimNode& Node, TConstArrayView<FVector> PushedTranslations)
	{
		REQUIRE(Node.GetPostAnimOp() != nullptr);
		for (const FVector& Translation : PushedTranslations)
		{
			Fixture.PushPose(Translation);
		}
		Node.GetPostAnimOp()->EvaluateValues(*Fixture.Evaluator);

		REQUIRE(Fixture.Evaluator->GetEvaluationStack().Num() == 1);
		return FEvaluatorFixture::GetRootTranslation(Fixture.Evaluator->GetEvaluationStack().Pop().Get());
	}

	// Updates the transition once and evaluates its post op on the given current source and target poses
	FVector EvaluateFirstUpdate(FEvaluatorFixture& Fixture, FGraphFixture& Graph, FUAFAnimNode& Transition, const FVector& SourceTranslation, const FVector& TargetTranslation)
	{
		Graph.Update(Transition, 0.033f);
		return EvaluatePostOp(Fixture, Transition, { SourceTranslation, TargetTranslation });
	}

	// Calls SetHistory, which is only open to subclasses.
	// Linear by default, so the plain cross-fade is easy to compute.
	class FDeadBlendTransitionWithHistory : public FUAFDeadBlendTransitionNode
	{
	public:
		FDeadBlendTransitionWithHistory(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr InSource, FUAFAnimNodePtr InTarget, const FPoseValueBundleSnapshot& InPrevSource,
			const FPoseValueBundleSnapshot& InCurrSource, const FPoseValueBundleSnapshot* InPrevTarget, EAlphaBlendOption InBlendOption = EAlphaBlendOption::Linear,
			const FUAFExtrapolateTowardsSettings& InExtrapolationSettings = FUAFExtrapolateTowardsSettings(), float InDuration = 1.0f, float InPoseDeltaTime = 0.033f)
			: FUAFDeadBlendTransitionNode(Context, InSource, InTarget, InDuration, InBlendOption, EUAFTimedTransitionPhaseSync::None, InExtrapolationSettings)
		{
			SetHistory(InPrevSource, InCurrSource, InPrevTarget, InPoseDeltaTime);
		}
	};

	FUAFDeadBlendTransitionNode& AsDeadBlendTransition(const FUAFAnimNodePtr& Node)
	{
		// Dead blend transitions have no interface id of their own to Cast with.
		REQUIRE(Node.IsValid());
		return *static_cast<FUAFDeadBlendTransitionNode*>(Node.GetReference());
	}

	FUAFMontageDeadBlendTransitionNode& AsMontageDeadBlendTransition(const FUAFAnimNodePtr& Node)
	{
		FUAFMontageDeadBlendTransitionNode* Transition = Cast<FUAFMontageDeadBlendTransitionNode>(Node);
		REQUIRE(Transition != nullptr);
		return *Transition;
	}

	// What a dead blend should output: the source extrapolated from its two poses, blended into the current target.
	FVector EvaluateExpectedDeadBlend(FEvaluatorFixture& Fixture, const FVector& PrevSource, const FVector& CurrSource, const FVector& PrevTarget, const FVector& CurrTarget,
		float ExtrapolationTime, float Alpha, EAlphaBlendOption BlendOption = EAlphaBlendOption::Linear,
		const FUAFExtrapolateTowardsSettings& ExtrapolationSettings = FUAFExtrapolateTowardsSettings(), float PoseDeltaTime = 0.033f)
	{
		FUAFExtrapolateTowardsPoseAnimOp ExtrapolateOp;
		ExtrapolateOp.SetPoseDeltaTime(PoseDeltaTime);
		ExtrapolateOp.SetExtrapolationTime(ExtrapolationTime);
		ExtrapolateOp.SetExtrapolationSettings(ExtrapolationSettings);

		FUAFBlendTwoAnimOp BlendOp;
		BlendOp.SetBlendOption(BlendOption);
		BlendOp.SetInterpolationAlpha(Alpha);

		Fixture.PushPose(PrevSource);
		Fixture.PushPose(CurrSource);
		Fixture.PushPose(PrevTarget);
		Fixture.PushPose(CurrTarget);
		ExtrapolateOp.EvaluateValues(*Fixture.Evaluator);

		Fixture.PushPose(CurrTarget);
		BlendOp.EvaluateValues(*Fixture.Evaluator);

		REQUIRE(Fixture.Evaluator->GetEvaluationStack().Num() == 1);
		return FEvaluatorFixture::GetRootTranslation(Fixture.Evaluator->GetEvaluationStack().Pop().Get());
	}

	// A null pose that records the total weight it is updated with.
	class FTotalWeightRecordingNode : public FUAFNullPoseNode
	{
	public:
		FTotalWeightRecordingNode(FUAFAnimGraphUpdateContext& Context, TArray<float>& InTotalWeights)
			: FUAFNullPoseNode(Context)
			, TotalWeights(&InTotalWeights)
		{
			InitializeAs<FTotalWeightRecordingNode>(Context);
		}

	protected:
		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			TotalWeights->Add(Context.GetTotalWeight());
		}

	private:
		TArray<float>* TotalWeights = nullptr;
	};
}

using namespace UE::UAF;
using namespace UE::UAF::Tests::MontageInertialization;

TEST_CASE("FUAFRollingPoseBufferAnimOp.RecordsTopPoseWithoutConsumingIt", "[UAF][UAFAnimNode][unit][MustPass]")
{
	// FPoseValueBundleStack allocates from the thread's MemStack, which requires a live mark
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FUAFRollingPoseBuffer Buffer;
	FUAFRollingPoseBufferAnimOp RecordOp;
	RecordOp.SetPoseBuffer(&Buffer);
	RecordOp.SetDeltaTime(0.033f);

	CHECK(Buffer.Num() == 0);
	CHECK(Buffer.GetRecordedPose(0) == nullptr);

	Fixture.PushPose(RootTranslationA);
	RecordOp.EvaluateValues(*Fixture.Evaluator);

	// The slot output still has to reach whatever sits above the slot
	REQUIRE(Fixture.Evaluator->GetEvaluationStack().Num() == 1);
	CHECK(FEvaluatorFixture::GetRootTranslation(Fixture.Evaluator->GetEvaluationStack().Pop().Get()).Equals(RootTranslationA));

	REQUIRE(Buffer.Num() == 1);
	const FUAFRecordedPose* Newest = Buffer.GetRecordedPose(0);
	REQUIRE(Newest != nullptr);
	CHECK(Fixture.GetRootTranslation(Newest->Pose).Equals(RootTranslationA));
	CHECK(Newest->DeltaTime == 0.033f);
	CHECK(Buffer.GetRecordedPose(1) == nullptr);
}

TEST_CASE("FUAFRollingPoseBufferAnimOp.KeepsTheMostRecentPosesWithTheirDeltaTimes", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FUAFRollingPoseBuffer Buffer(/*InCapacity*/ 4);
	FUAFRollingPoseBufferAnimOp RecordOp;
	RecordOp.SetPoseBuffer(&Buffer);

	// Five recordings into four entries, so the buffer wraps once and the oldest is replaced
	const FVector RootTranslations[] = { RootTranslationA, RootTranslationB, RootTranslationC, RootTranslationA + RootTranslationB, RootTranslationB + RootTranslationC };
	const float DeltaTimes[] = { 0.01f, 0.02f, 0.03f, 0.04f, 0.05f };
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(RootTranslations); ++Index)
	{
		RecordOp.SetDeltaTime(DeltaTimes[Index]);
		Fixture.PushPose(RootTranslations[Index]);
		RecordOp.EvaluateValues(*Fixture.Evaluator);
		const FPoseValueBundleCoWRef SlotOutput = Fixture.Evaluator->GetEvaluationStack().Pop();
	}

	REQUIRE(Buffer.Num() == 4);
	for (int32 FramesAgo = 0; FramesAgo < 4; ++FramesAgo)
	{
		const int32 RecordingIndex = UE_ARRAY_COUNT(RootTranslations) - 1 - FramesAgo;
		const FUAFRecordedPose* Recording = Buffer.GetRecordedPose(FramesAgo);
		REQUIRE(Recording != nullptr);
		CHECK(Fixture.GetRootTranslation(Recording->Pose).Equals(RootTranslations[RecordingIndex]));
		CHECK(Recording->DeltaTime == DeltaTimes[RecordingIndex]);
	}

	CHECK(Buffer.GetRecordedPose() == Buffer.GetRecordedPose(0));
	CHECK(Buffer.GetRecordedPose(4) == nullptr);
	CHECK(Buffer.GetRecordedPose(-1) == nullptr);
}

TEST_CASE("FUAFRollingPoseBuffer.CapacityRoundsUpToAPowerOfTwo", "[UAF][UAFAnimNode][unit][MustPass]")
{
	CHECK(FUAFRollingPoseBuffer(/*InCapacity*/ 1).GetCapacity() == 1);
	CHECK(FUAFRollingPoseBuffer(/*InCapacity*/ 2).GetCapacity() == 2);
	CHECK(FUAFRollingPoseBuffer(/*InCapacity*/ 3).GetCapacity() == 4);
}

TEST_CASE("FUAFRollingPoseBuffer.SetCapacityDiscardsRecordings", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FUAFRollingPoseBuffer Buffer;
	CHECK(Buffer.GetCapacity() == 2);

	Buffer.Record(Fixture.MakePose(RootTranslationA), 0.033f);
	REQUIRE(Buffer.Num() == 1);

	Buffer.SetCapacity(4);
	CHECK(Buffer.GetCapacity() == 4);
	CHECK(Buffer.Num() == 0);
	CHECK(Buffer.GetRecordedPose(0) == nullptr);

	Buffer.Record(Fixture.MakePose(RootTranslationB), 0.033f);
	Buffer.Reset();
	CHECK(Buffer.Num() == 0);
	CHECK(Buffer.GetCapacity() == 4);
}

TEST_CASE("FUAFReadPoseFromSnapshotNode.PushesItsOwnSnapshot", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	FUAFAnimNodePtr ReadPoseNode;
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);

		// The snapshot goes out of scope before the node evaluates, so the node has to hold a copy
		const FPoseValueBundleSnapshot Snapshot(Fixture.MakePose(RootTranslationA));
		ReadPoseNode = MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, Snapshot);
	}

	FUAFAnimOp* ReadPoseOp = ReadPoseNode->GetPostAnimOp();
	REQUIRE(ReadPoseOp != nullptr);
	ReadPoseOp->EvaluateValues(*Fixture.Evaluator);

	REQUIRE(Fixture.Evaluator->GetEvaluationStack().Num() == 1);
	CHECK(FEvaluatorFixture::GetRootTranslation(Fixture.Evaluator->GetEvaluationStack().Pop().Get()).Equals(RootTranslationA));

	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		ReadPoseNode = nullptr;
	}
}

TEST_CASE("FUAFMontageInertialTransitionNode.StartsFromTheRecordedSource", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	FUAFAnimNodePtr Transition;
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Transition = MakeAnimNode<FUAFMontageInertialTransitionNode>(Context,
			MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationB))),
			MakeAnimNode<FUAFNullPoseNode>(Context),
			FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationA)), /*InDuration*/ 1.0f, /*InPoseDeltaTime*/ 0.033f);
	}

	FUAFMontageInertialTransitionNode& InertialTransition = AsInertialTransition(Transition);

	// Both source poses already exist, so the first update inertializes instead of freezing on the source while recording it
	Graph.Update(*Transition, 0.033f);
	REQUIRE(InertialTransition.GetPostAnimOp() != nullptr);
	Fixture.PushPose(RootTranslationB);
	Fixture.PushPose(RootTranslationC);
	InertialTransition.GetPostAnimOp()->EvaluateValues(*Fixture.Evaluator);

	REQUIRE(Fixture.Evaluator->GetEvaluationStack().Num() == 1);
	const FVector OutputTranslation = FEvaluatorFixture::GetRootTranslation(Fixture.Evaluator->GetEvaluationStack().Pop().Get());
	CHECK_FALSE(OutputTranslation.Equals(RootTranslationB));
	CHECK_FALSE(OutputTranslation.Equals(RootTranslationC));

	// The target is shown at full weight under the decaying offset, not cross-faded in
	CHECK(InertialTransition.GetChildBlendWeight(/*Source*/ 0) == 0.0f);
	CHECK(InertialTransition.GetChildBlendWeight(/*Target*/ 1) == 1.0f);

	CHECK(InertialTransition.GetMontageTransitionState() == EUAFMontageTransitionState::BlendActive);
	CHECK_FALSE(InertialTransition.IsAdditive());

	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Transition = nullptr;
	}
}

TEST_CASE("FUAFMontageInertialTransitionNode.DropsTheSourceAfterItsFirstUpdate", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	FUAFAnimNodePtr Transition;
	FUAFAnimNodePtr Target;
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Target = MakeAnimNode<FUAFNullPoseNode>(Context);
		Transition = MakeAnimNode<FUAFMontageInertialTransitionNode>(Context,
			MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationB))), Target,
			FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationA)), /*InDuration*/ 1.0f, /*InPoseDeltaTime*/ 0.033f);
	}

	FUAFMontageInertialTransitionNode& InertialTransition = AsInertialTransition(Transition);

	// The first update still pops the recorded source to capture it
	Graph.Update(*Transition, 0.033f);
	CHECK(InertialTransition.GetSource().IsValid());
	REQUIRE(InertialTransition.GetPostAnimOp() != nullptr);
	Fixture.PushPose(RootTranslationB);
	Fixture.PushPose(RootTranslationC);
	InertialTransition.GetPostAnimOp()->EvaluateValues(*Fixture.Evaluator);
	REQUIRE(Fixture.Evaluator->GetEvaluationStack().Num() == 1);
	const FPoseValueBundleCoWRef FirstOutput = Fixture.Evaluator->GetEvaluationStack().Pop();

	// From then on only the target is evaluated
	Graph.Update(*Transition, 0.033f);
	CHECK_FALSE(InertialTransition.GetSource().IsValid());
	REQUIRE(InertialTransition.GetPostAnimOp() != nullptr);
	Fixture.PushPose(RootTranslationC);
	InertialTransition.GetPostAnimOp()->EvaluateValues(*Fixture.Evaluator);
	REQUIRE(Fixture.Evaluator->GetEvaluationStack().Num() == 1);
	const FPoseValueBundleCoWRef SecondOutput = Fixture.Evaluator->GetEvaluationStack().Pop();

	CHECK(InertialTransition.GetTarget() == Target);
	CHECK_FALSE(InertialTransition.IsComplete());

	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Target = nullptr;
		Transition = nullptr;
	}
}

TEST_CASE("FUAFMontageInertialTransitionNode.CompletingOnTheFirstUpdateLeavesNoOps", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FGraphFixture Graph;
	FUAFAnimNodePtr Transition;
	FUAFAnimNodePtr Target;
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Target = MakeAnimNode<FUAFNullPoseNode>(Context);
		Transition = MakeAnimNode<FUAFMontageInertialTransitionNode>(Context,
			MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot()), Target,
			FPoseValueBundleSnapshot(), /*InDuration*/ 0.01f, /*InPoseDeltaTime*/ 0.033f);
	}

	FUAFMontageInertialTransitionNode& InertialTransition = AsInertialTransition(Transition);

	// The duration is shorter than the delta time. The source is gone, so ops that pop it would unbalance the stack.
	Graph.Update(*Transition, 0.033f);
	CHECK(InertialTransition.IsComplete());
	CHECK(InertialTransition.GetPostAnimOp() == nullptr);
	CHECK_FALSE(InertialTransition.GetSource().IsValid());
	CHECK(InertialTransition.GetTarget() == Target);
	CHECK(InertialTransition.GetMontageTransitionState() == EUAFMontageTransitionState::BlendCompleteToTarget);

	// The timed transition ensures on later updates if a completed transition still has ops
	Graph.Update(*Transition, 0.033f);
	CHECK(InertialTransition.GetPostAnimOp() == nullptr);

	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Target = nullptr;
		Transition = nullptr;
	}
}

TEST_CASE("FUAFInertialBlendTransitionNode.CompletingOnTheSecondUpdateLeavesNoOps", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FGraphFixture Graph;
	FUAFAnimNodePtr Transition;
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Transition = MakeAnimNode<FUAFInertialBlendTransitionNode>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context), /*InDuration*/ 0.05f);
	}

	// Inertial blend transitions have no interface id of their own to Cast with
	const FUAFInertialBlendTransitionNode* InertialTransition = static_cast<const FUAFInertialBlendTransitionNode*>(Transition.GetReference());

	// The first update records the source and target
	Graph.Update(*Transition, 0.033f);
	CHECK_FALSE(InertialTransition->IsComplete());
	CHECK(InertialTransition->GetPostAnimOp() != nullptr);

	// The second update completes the transition. The source is gone, so ops that pop it would unbalance the stack.
	Graph.Update(*Transition, 0.033f);
	CHECK(InertialTransition->IsComplete());
	CHECK_FALSE(InertialTransition->GetSource().IsValid());
	CHECK(InertialTransition->GetPostAnimOp() == nullptr);

	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Transition = nullptr;
	}
}

TEST_CASE("FUAFInertialBlendTransitionNode.SetHistoryUsesTheTargetHistoryWhenGiven", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	const FPoseValueBundleSnapshot PrevSource(Fixture.MakePose(RootTranslationA));
	const FPoseValueBundleSnapshot PrevTarget(Fixture.MakePose(RootTranslationA));

	FUAFAnimNodePtr TargetAtRest;
	FUAFAnimNodePtr TargetWithHistory;
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		TargetAtRest = MakeAnimNode<FInertialBlendTransitionWithHistory>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context), PrevSource, nullptr);
		TargetWithHistory = MakeAnimNode<FInertialBlendTransitionWithHistory>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context), PrevSource, &PrevTarget);
	}

	// Both start from the same source, only the target velocity differs
	const FVector OutputAtRest = EvaluateFirstUpdate(Fixture, Graph, *TargetAtRest, RootTranslationB, RootTranslationC);
	const FVector OutputWithHistory = EvaluateFirstUpdate(Fixture, Graph, *TargetWithHistory, RootTranslationB, RootTranslationC);
	CHECK_FALSE(OutputAtRest.Equals(RootTranslationB));
	CHECK_FALSE(OutputWithHistory.Equals(OutputAtRest));

	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		TargetAtRest = nullptr;
		TargetWithHistory = nullptr;
	}
}

TEST_CASE("FUAFMontageInertialTransitionNode.PrunesACompletedMontageTransitionInItsTarget", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FGraphFixture Graph;
	FUAFAnimNodePtr Transition;
	FUAFAnimNodePtr Input;
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Input = MakeAnimNode<FUAFNullPoseNode>(Context);

		// Without montage slot data a montage transition resolves back to its source on its first update
		const FUAFAnimNodePtr MontageTree = MakeAnimNode<FUAFMontageBlendTransitionNode>(Context, Input, MakeAnimNode<FUAFNullPoseNode>(Context), /*InMontageInstanceID*/ 0);

		Transition = MakeAnimNode<FUAFMontageInertialTransitionNode>(Context,
			MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot()), MontageTree,
			FPoseValueBundleSnapshot(), /*InDuration*/ 1.0f, /*InPoseDeltaTime*/ 0.033f);
	}

	FUAFMontageInertialTransitionNode& InertialTransition = AsInertialTransition(Transition);

	// The montage transition completes after we updated, it notifies us rather than the slot
	Graph.Update(*Transition, 0.033f);
	REQUIRE(Cast<IUAFMontageTransitionNode>(InertialTransition.GetTarget()) != nullptr);

	Graph.Update(*Transition, 0.033f);
	CHECK(InertialTransition.GetTarget() == Input);
	CHECK(Input->GetParent() == Transition.GetReference());

	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Input = nullptr;
		Transition = nullptr;
	}
}

TEST_CASE("FUAFMontageInertialTransitionNode.SetMontageTreeReplacesTheTarget", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FGraphFixture Graph;
	FUAFAnimNodePtr Transition;
	FUAFAnimNodePtr OldTree;
	FUAFAnimNodePtr NewTree;
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		OldTree = MakeAnimNode<FUAFNullPoseNode>(Context);
		Transition = MakeAnimNode<FUAFMontageInertialTransitionNode>(Context,
			MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot()), OldTree,
			FPoseValueBundleSnapshot(), /*InDuration*/ 1.0f, /*InPoseDeltaTime*/ 0.033f);
	}

	Graph.Update(*Transition, 0.033f);

	// The slot inserts a montage that starts mid-inertialization by wrapping the tree and handing it back
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.033f);
		FUAFMontageInertialTransitionNode& InertialTransition = AsInertialTransition(Transition);

		InertialTransition.SetMontageTree(nullptr);
		CHECK(OldTree->GetParent() == nullptr);

		NewTree = MakeAnimNode<FUAFMontageBlendTransitionNode>(Context, OldTree, MakeAnimNode<FUAFNullPoseNode>(Context), /*InMontageInstanceID*/ 0);
		InertialTransition.SetMontageTree(NewTree);
	}

	FUAFMontageInertialTransitionNode& InertialTransition = AsInertialTransition(Transition);
	CHECK(InertialTransition.GetTarget() == NewTree);
	CHECK(NewTree->GetParent() == Transition.GetReference());
	CHECK(Cast<IUAFTransitionNode>(NewTree)->GetSource() == OldTree);
	CHECK_FALSE(InertialTransition.IsComplete());

	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		OldTree = nullptr;
		NewTree = nullptr;
		Transition = nullptr;
	}
}

TEST_CASE("IUAFMontageTransitionNode.PruneFollowsCompletedTransitionsToTheSideTheyResolvedTo", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FGraphFixture Graph;
	FUAFAnimNodePtr Outer;
	FUAFAnimNodePtr Input;
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Input = MakeAnimNode<FUAFNullPoseNode>(Context);

		// Outer [ Inertial [ ReadPoseFromSnapshot, Inner [ Input, Montage ] ], Montage ]
		// Without slot data both montage transitions resolve to their source, the inertial transition always resolves to its target
		const FUAFAnimNodePtr Inner = MakeAnimNode<FUAFMontageBlendTransitionNode>(Context, Input, MakeAnimNode<FUAFNullPoseNode>(Context), /*InMontageInstanceID*/ 0);
		const FUAFAnimNodePtr Inertial = MakeAnimNode<FUAFMontageInertialTransitionNode>(Context,
			MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot()), Inner,
			FPoseValueBundleSnapshot(), /*InDuration*/ 0.01f, /*InPoseDeltaTime*/ 0.033f);
		Outer = MakeAnimNode<FUAFMontageBlendTransitionNode>(Context, Inertial, MakeAnimNode<FUAFNullPoseNode>(Context), /*InMontageInstanceID*/ 1);
	}

	// One update completes all three. Each completes during its own PreUpdate, after its parent already tried to prune it.
	Graph.Update(*Outer, 0.033f);

	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.033f);

		IUAFMontageTransitionNode* OuterTransition = Cast<IUAFMontageTransitionNode>(Outer);
		REQUIRE(OuterTransition != nullptr);
		REQUIRE(OuterTransition->GetMontageTransitionState() == EUAFMontageTransitionState::BlendCompleteToSource);

		const FUAFAnimNodePtr Resolved = OuterTransition->PruneSource();
		CHECK(Resolved == Input);
		CHECK(Input->GetParent() == nullptr);
	}

	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Input = nullptr;
		Outer = nullptr;
	}
}

TEST_CASE("FUAFDeadBlendTransitionNode.SetHistoryExtrapolatesImmediately", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	FUAFAnimNodePtr Transition;
	const FScopedNodeRelease Release{ Graph, { &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Transition = MakeAnimNode<FDeadBlendTransitionWithHistory>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context),
			FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationA)), FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationB)), nullptr);
	}

	// The source moved from A to B, so the first update already extrapolates it rather than cross-fading the frozen B.
	const float Alpha = 0.033f;
	const FVector Output = EvaluateFirstUpdate(Fixture, Graph, *Transition, RootTranslationB, RootTranslationC);
	const FVector Expected = EvaluateExpectedDeadBlend(Fixture, RootTranslationA, RootTranslationB, RootTranslationC, RootTranslationC, /*ExtrapolationTime*/ 0.033f, Alpha);

	CHECK_FALSE(Output.Equals(FMath::Lerp(RootTranslationB, RootTranslationC, Alpha)));
	CHECK(Output.Equals(Expected));
}

TEST_CASE("FUAFDeadBlendTransitionNode.SetHistoryIgnoresSourceNodePose", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	FUAFAnimNodePtr Transition;
	const FScopedNodeRelease Release{ Graph, { &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Transition = MakeAnimNode<FDeadBlendTransitionWithHistory>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context),
			FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationA)), FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationB)), nullptr);
	}

	// The source node outputs a pose that differs from the history, and it is discarded.
	const FVector Output = EvaluateFirstUpdate(Fixture, Graph, *Transition, RootTranslationA + RootTranslationB, RootTranslationC);
	CHECK(Output.Equals(EvaluateExpectedDeadBlend(Fixture, RootTranslationA, RootTranslationB, RootTranslationC, RootTranslationC, /*ExtrapolationTime*/ 0.033f, /*Alpha*/ 0.033f)));
}

TEST_CASE("FUAFDeadBlendTransitionNode.SetHistorySurvivesUnevaluatedUpdate", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	FUAFAnimNodePtr Transition;
	const FScopedNodeRelease Release{ Graph, { &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Transition = MakeAnimNode<FDeadBlendTransitionWithHistory>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context),
			FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationA)), FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationB)), nullptr);
	}

	// The first update's ops never run, so the target is never recorded.
	// The source still comes from the history, so it is held rather than snapping to the target.
	Graph.Update(*Transition, 0.033f);
	Graph.Update(*Transition, 0.033f);
	CHECK_FALSE(AsDeadBlendTransition(Transition).GetSource().IsValid());

	const float Alpha = 0.066f;
	const FVector Output = EvaluatePostOp(Fixture, *Transition, { RootTranslationC });
	CHECK_FALSE(Output.Equals(RootTranslationC));
	CHECK(Output.Equals(FMath::Lerp(RootTranslationB, RootTranslationC, Alpha)));
}

TEST_CASE("FUAFDeadBlendTransitionNode.SetHistoryUsesHistoryInterval", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	// The history interval differs from the update delta time, and A to B over it stays under the velocity limit.
	const float HistoryInterval = 0.05f;

	FUAFAnimNodePtr Transition;
	const FScopedNodeRelease Release{ Graph, { &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Transition = MakeAnimNode<FDeadBlendTransitionWithHistory>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context),
			FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationA)), FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationB)), nullptr, EAlphaBlendOption::Linear, FUAFExtrapolateTowardsSettings(), /*InDuration*/ 1.0f, HistoryInterval);
	}

	const FVector Output = EvaluateFirstUpdate(Fixture, Graph, *Transition, RootTranslationB, RootTranslationC);
	CHECK(Output.Equals(EvaluateExpectedDeadBlend(Fixture, RootTranslationA, RootTranslationB, RootTranslationC, RootTranslationC, 0.033f, 0.033f,
		EAlphaBlendOption::Linear, FUAFExtrapolateTowardsSettings(), HistoryInterval)));
	CHECK_FALSE(Output.Equals(EvaluateExpectedDeadBlend(Fixture, RootTranslationA, RootTranslationB, RootTranslationC, RootTranslationC, 0.033f, 0.033f)));
}

TEST_CASE("FUAFDeadBlendTransitionNode.SetHistoryWithoutTargetHistoryKeepsExtrapolating", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	FUAFAnimNodePtr Transition;
	const FScopedNodeRelease Release{ Graph, { &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Transition = MakeAnimNode<FDeadBlendTransitionWithHistory>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context),
			FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationA)), FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationB)), nullptr);
	}

	EvaluateFirstUpdate(Fixture, Graph, *Transition, RootTranslationB, RootTranslationC);

	// Only the target is left.
	// The current target pose must still stand in for the missing target history.
	Graph.Update(*Transition, 0.033f);
	CHECK_FALSE(AsDeadBlendTransition(Transition).GetSource().IsValid());
	const float Alpha = 0.066f;
	const FVector Output = EvaluatePostOp(Fixture, *Transition, { RootTranslationC });
	const FVector Expected = EvaluateExpectedDeadBlend(Fixture, RootTranslationA, RootTranslationB, RootTranslationC, RootTranslationC, /*ExtrapolationTime*/ 0.066f, Alpha);

	CHECK_FALSE(Output.Equals(FMath::Lerp(RootTranslationB, RootTranslationC, Alpha)));
	CHECK(Output.Equals(Expected));
}

TEST_CASE("FUAFDeadBlendTransitionNode.SetHistoryUsesTargetHistory", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	const FPoseValueBundleSnapshot PrevSource(Fixture.MakePose(RootTranslationA));
	const FPoseValueBundleSnapshot CurrSource(Fixture.MakePose(RootTranslationB));
	const FPoseValueBundleSnapshot PrevTarget(Fixture.MakePose(RootTranslationA));

	// The target velocity only changes how fast the extrapolation decays.
	// With the default threshold both cases decay at the minimum time, so a wider threshold lets the target velocity show.
	FUAFExtrapolateTowardsSettings Settings;
	Settings.TranslationThreshold = 20.0f;

	FUAFAnimNodePtr TargetAtRest;
	FUAFAnimNodePtr TargetWithHistory;
	const FScopedNodeRelease Release{ Graph, { &TargetAtRest, &TargetWithHistory } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		TargetAtRest = MakeAnimNode<FDeadBlendTransitionWithHistory>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context),
			PrevSource, CurrSource, nullptr, EAlphaBlendOption::Linear, Settings);
		TargetWithHistory = MakeAnimNode<FDeadBlendTransitionWithHistory>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context),
			PrevSource, CurrSource, &PrevTarget, EAlphaBlendOption::Linear, Settings);
	}

	const FVector OutputAtRest = EvaluateFirstUpdate(Fixture, Graph, *TargetAtRest, RootTranslationB, RootTranslationC);
	const FVector OutputWithHistory = EvaluateFirstUpdate(Fixture, Graph, *TargetWithHistory, RootTranslationB, RootTranslationC);

	CHECK(OutputAtRest.Equals(EvaluateExpectedDeadBlend(Fixture, RootTranslationA, RootTranslationB, RootTranslationC, RootTranslationC, 0.033f, 0.033f, EAlphaBlendOption::Linear, Settings)));
	CHECK(OutputWithHistory.Equals(EvaluateExpectedDeadBlend(Fixture, RootTranslationA, RootTranslationB, RootTranslationA, RootTranslationC, 0.033f, 0.033f, EAlphaBlendOption::Linear, Settings)));
	CHECK_FALSE(OutputWithHistory.Equals(OutputAtRest));

	// Once the source is gone the target history must still be the one SetHistory was given.
	Graph.Update(*TargetWithHistory, 0.033f);
	const FVector SecondOutputWithHistory = EvaluatePostOp(Fixture, *TargetWithHistory, { RootTranslationC });
	CHECK(SecondOutputWithHistory.Equals(EvaluateExpectedDeadBlend(Fixture, RootTranslationA, RootTranslationB, RootTranslationA, RootTranslationC, 0.066f, 0.066f, EAlphaBlendOption::Linear, Settings)));
}

TEST_CASE("FUAFDeadBlendTransitionNode.SetHistoryUsesExtrapolationSettings", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	// Without any translation velocity the source stays where it was last recorded.
	FUAFExtrapolateTowardsSettings Frozen;
	Frozen.MaxTranslationVelocity = 0.0f;

	FUAFAnimNodePtr Transition;
	const FScopedNodeRelease Release{ Graph, { &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Transition = MakeAnimNode<FDeadBlendTransitionWithHistory>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context),
			FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationA)), FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationB)), nullptr, EAlphaBlendOption::Linear, Frozen);
	}

	const FVector Output = EvaluateFirstUpdate(Fixture, Graph, *Transition, RootTranslationB, RootTranslationC);
	CHECK(Output.Equals(FMath::Lerp(RootTranslationB, RootTranslationC, 0.033f)));
}

TEST_CASE("FUAFDeadBlendTransitionNode.SetHistoryUsesBlendOption", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	const FPoseValueBundleSnapshot PrevSource(Fixture.MakePose(RootTranslationA));
	const FPoseValueBundleSnapshot CurrSource(Fixture.MakePose(RootTranslationB));

	FUAFAnimNodePtr Linear;
	FUAFAnimNodePtr HermiteCubic;
	const FScopedNodeRelease Release{ Graph, { &Linear, &HermiteCubic } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Linear = MakeAnimNode<FDeadBlendTransitionWithHistory>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context),
			PrevSource, CurrSource, nullptr, EAlphaBlendOption::Linear);
		HermiteCubic = MakeAnimNode<FDeadBlendTransitionWithHistory>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context),
			PrevSource, CurrSource, nullptr, EAlphaBlendOption::HermiteCubic);
	}

	const FVector LinearOutput = EvaluateFirstUpdate(Fixture, Graph, *Linear, RootTranslationB, RootTranslationC);
	const FVector HermiteCubicOutput = EvaluateFirstUpdate(Fixture, Graph, *HermiteCubic, RootTranslationB, RootTranslationC);

	CHECK(LinearOutput.Equals(EvaluateExpectedDeadBlend(Fixture, RootTranslationA, RootTranslationB, RootTranslationC, RootTranslationC, 0.033f, 0.033f, EAlphaBlendOption::Linear)));
	CHECK(HermiteCubicOutput.Equals(EvaluateExpectedDeadBlend(Fixture, RootTranslationA, RootTranslationB, RootTranslationC, RootTranslationC, 0.033f, 0.033f, EAlphaBlendOption::HermiteCubic)));
	CHECK_FALSE(LinearOutput.Equals(HermiteCubicOutput));
}

TEST_CASE("FUAFDeadBlendTransitionNode.WithoutHistoryRecordsForTwoUpdates", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	FUAFAnimNodePtr Transition;
	const FScopedNodeRelease Release{ Graph, { &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Transition = MakeAnimNode<FUAFDeadBlendTransitionNode>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context),
			/*InDuration*/ 1.0f, EAlphaBlendOption::Linear);
	}

	// The first two updates record the source and cross-fade it plainly.
	CHECK(EvaluateFirstUpdate(Fixture, Graph, *Transition, RootTranslationA, RootTranslationC).Equals(FMath::Lerp(RootTranslationA, RootTranslationC, 0.033f)));
	CHECK(EvaluateFirstUpdate(Fixture, Graph, *Transition, RootTranslationB, RootTranslationC).Equals(FMath::Lerp(RootTranslationB, RootTranslationC, 0.066f)));

	// Both recordings happened inside the transition, so the newest one is one update old.
	Graph.Update(*Transition, 0.033f);
	const FVector Output = EvaluatePostOp(Fixture, *Transition, { RootTranslationC });
	CHECK(Output.Equals(EvaluateExpectedDeadBlend(Fixture, RootTranslationA, RootTranslationB, RootTranslationC, RootTranslationC, /*ExtrapolationTime*/ 0.033f, /*Alpha*/ 0.099f)));
}

TEST_CASE("FUAFDeadBlendTransitionNode.SetHistoryInstantCompleteLeavesNoOps", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FGraphFixture Graph;
	FUAFAnimNodePtr Transition;
	const FScopedNodeRelease Release{ Graph, { &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Transition = MakeAnimNode<FDeadBlendTransitionWithHistory>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context),
			FPoseValueBundleSnapshot(), FPoseValueBundleSnapshot(), nullptr, EAlphaBlendOption::Linear, FUAFExtrapolateTowardsSettings(), /*InDuration*/ 0.01f);
	}

	FUAFDeadBlendTransitionNode& DeadBlend = AsDeadBlendTransition(Transition);

	// The duration is shorter than the delta time. The source is gone, so ops that pop it would unbalance the stack.
	Graph.Update(*Transition, 0.033f);
	CHECK(DeadBlend.IsComplete());
	CHECK(DeadBlend.GetPostAnimOp() == nullptr);
	CHECK_FALSE(DeadBlend.GetSource().IsValid());
}

TEST_CASE("FUAFMontageDeadBlendTransitionNode.StartsFromRecordedSource", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	FUAFAnimNodePtr RecordedSource;
	FUAFAnimNodePtr Transition;
	const FScopedNodeRelease Release{ Graph, { &RecordedSource, &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		RecordedSource = MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationB)));
		Transition = MakeAnimNode<FUAFMontageDeadBlendTransitionNode>(Context, RecordedSource, MakeAnimNode<FUAFNullPoseNode>(Context),
			FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationA)), FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationB)), /*InDuration*/ 1.0f, /*InPoseDeltaTime*/ 0.033f,
			EAlphaBlendOption::Linear, FUAFExtrapolateTowardsSettings());
	}

	FUAFMontageDeadBlendTransitionNode& DeadBlendTransition = AsMontageDeadBlendTransition(Transition);
	CHECK(DeadBlendTransition.GetSource() == RecordedSource);

	const FVector Output = EvaluateFirstUpdate(Fixture, Graph, *Transition, RootTranslationB, RootTranslationC);
	CHECK(Output.Equals(EvaluateExpectedDeadBlend(Fixture, RootTranslationA, RootTranslationB, RootTranslationC, RootTranslationC, 0.033f, 0.033f)));

	CHECK(DeadBlendTransition.GetMontageTransitionState() == EUAFMontageTransitionState::BlendActive);
	CHECK_FALSE(DeadBlendTransition.IsAdditive());
}

TEST_CASE("FUAFMontageDeadBlendTransitionNode.DropsSourceAfterFirstUpdate", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	FUAFAnimNodePtr Transition;
	FUAFAnimNodePtr Target;
	const FScopedNodeRelease Release{ Graph, { &Target, &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Target = MakeAnimNode<FUAFNullPoseNode>(Context);
		Transition = MakeAnimNode<FUAFMontageDeadBlendTransitionNode>(Context,
			MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationB))), Target,
			FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationA)), FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationB)), /*InDuration*/ 1.0f, /*InPoseDeltaTime*/ 0.033f,
			EAlphaBlendOption::Linear, FUAFExtrapolateTowardsSettings());
	}

	FUAFMontageDeadBlendTransitionNode& DeadBlendTransition = AsMontageDeadBlendTransition(Transition);

	// The first update still pops the recorded source.
	Graph.Update(*Transition, 0.033f);
	CHECK(DeadBlendTransition.GetSource().IsValid());
	const FVector FirstOutput = EvaluatePostOp(Fixture, *Transition, { RootTranslationB, RootTranslationC });
	CHECK(FirstOutput.Equals(EvaluateExpectedDeadBlend(Fixture, RootTranslationA, RootTranslationB, RootTranslationC, RootTranslationC, 0.033f, 0.033f)));

	// From then on only the target is evaluated.
	Graph.Update(*Transition, 0.033f);
	CHECK_FALSE(DeadBlendTransition.GetSource().IsValid());
	const FVector SecondOutput = EvaluatePostOp(Fixture, *Transition, { RootTranslationC });
	CHECK(SecondOutput.Equals(EvaluateExpectedDeadBlend(Fixture, RootTranslationA, RootTranslationB, RootTranslationC, RootTranslationC, 0.066f, 0.066f)));

	CHECK(DeadBlendTransition.GetTarget() == Target);
	CHECK_FALSE(DeadBlendTransition.IsComplete());
}

TEST_CASE("FUAFMontageDeadBlendTransitionNode.InstantCompleteLeavesNoOps", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FGraphFixture Graph;
	FUAFAnimNodePtr Transition;
	FUAFAnimNodePtr Target;
	const FScopedNodeRelease Release{ Graph, { &Target, &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Target = MakeAnimNode<FUAFNullPoseNode>(Context);
		Transition = MakeAnimNode<FUAFMontageDeadBlendTransitionNode>(Context,
			MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot()), Target,
			FPoseValueBundleSnapshot(), FPoseValueBundleSnapshot(), /*InDuration*/ 0.01f, /*InPoseDeltaTime*/ 0.033f, EAlphaBlendOption::Linear, FUAFExtrapolateTowardsSettings());
	}

	FUAFMontageDeadBlendTransitionNode& DeadBlendTransition = AsMontageDeadBlendTransition(Transition);

	Graph.Update(*Transition, 0.033f);
	CHECK(DeadBlendTransition.IsComplete());
	CHECK(DeadBlendTransition.GetTarget() == Target);
	CHECK(DeadBlendTransition.GetMontageTransitionState() == EUAFMontageTransitionState::BlendCompleteToTarget);

	// The timed transition ensures on later updates if a completed transition still has ops.
	Graph.Update(*Transition, 0.033f);
	CHECK(DeadBlendTransition.GetPostAnimOp() == nullptr);
}

TEST_CASE("FUAFMontageDeadBlendTransitionNode.PrunesCompletedTargetTransition", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FGraphFixture Graph;
	FUAFAnimNodePtr Transition;
	FUAFAnimNodePtr Input;
	const FScopedNodeRelease Release{ Graph, { &Input, &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Input = MakeAnimNode<FUAFNullPoseNode>(Context);

		// Without montage slot data a montage transition resolves back to its source on its first update.
		const FUAFAnimNodePtr MontageTree = MakeAnimNode<FUAFMontageBlendTransitionNode>(Context, Input, MakeAnimNode<FUAFNullPoseNode>(Context), /*InMontageInstanceID*/ 0);

		Transition = MakeAnimNode<FUAFMontageDeadBlendTransitionNode>(Context,
			MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot()), MontageTree,
			FPoseValueBundleSnapshot(), FPoseValueBundleSnapshot(), /*InDuration*/ 1.0f, /*InPoseDeltaTime*/ 0.033f, EAlphaBlendOption::Linear, FUAFExtrapolateTowardsSettings());
	}

	FUAFMontageDeadBlendTransitionNode& DeadBlendTransition = AsMontageDeadBlendTransition(Transition);

	// The montage transition completes after we updated.
	// It notifies us rather than the slot.
	Graph.Update(*Transition, 0.033f);
	REQUIRE(Cast<IUAFMontageTransitionNode>(DeadBlendTransition.GetTarget()) != nullptr);

	Graph.Update(*Transition, 0.033f);
	CHECK(DeadBlendTransition.GetTarget() == Input);
	CHECK(Input->GetParent() == Transition.GetReference());
}

TEST_CASE("FUAFMontageDeadBlendTransitionNode.SetMontageTreeReplacesTarget", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FGraphFixture Graph;
	FUAFAnimNodePtr Transition;
	FUAFAnimNodePtr OldTree;
	FUAFAnimNodePtr NewTree;
	const FScopedNodeRelease Release{ Graph, { &OldTree, &NewTree, &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		OldTree = MakeAnimNode<FUAFNullPoseNode>(Context);
		Transition = MakeAnimNode<FUAFMontageDeadBlendTransitionNode>(Context,
			MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot()), OldTree,
			FPoseValueBundleSnapshot(), FPoseValueBundleSnapshot(), /*InDuration*/ 1.0f, /*InPoseDeltaTime*/ 0.033f, EAlphaBlendOption::Linear, FUAFExtrapolateTowardsSettings());
	}

	Graph.Update(*Transition, 0.033f);

	// The slot inserts a montage that starts mid-inertialization by wrapping the tree and handing it back.
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.033f);
		IUAFMontageInertializationTransitionNode* InertializationTransition = Cast<IUAFMontageInertializationTransitionNode>(Transition);
		REQUIRE(InertializationTransition != nullptr);

		InertializationTransition->SetMontageTree(nullptr);
		CHECK(OldTree->GetParent() == nullptr);

		NewTree = MakeAnimNode<FUAFMontageBlendTransitionNode>(Context, OldTree, MakeAnimNode<FUAFNullPoseNode>(Context), /*InMontageInstanceID*/ 0);
		InertializationTransition->SetMontageTree(NewTree);
		CHECK(InertializationTransition->GetMontageTree() == NewTree);
	}

	FUAFMontageDeadBlendTransitionNode& DeadBlendTransition = AsMontageDeadBlendTransition(Transition);
	CHECK(DeadBlendTransition.GetTarget() == NewTree);
	CHECK(NewTree->GetParent() == Transition.GetReference());
	CHECK_FALSE(DeadBlendTransition.IsComplete());
}

TEST_CASE("FUAFMontageDeadBlendTransitionNode.KeepsTargetAtFullWeight", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FGraphFixture Graph;
	TArray<float> TargetTotalWeights;
	FUAFAnimNodePtr Transition;
	const FScopedNodeRelease Release{ Graph, { &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Transition = MakeAnimNode<FUAFMontageDeadBlendTransitionNode>(Context,
			MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot()), MakeAnimNode<FTotalWeightRecordingNode>(Context, TargetTotalWeights),
			FPoseValueBundleSnapshot(), FPoseValueBundleSnapshot(), /*InDuration*/ 1.0f, /*InPoseDeltaTime*/ 0.033f, EAlphaBlendOption::Linear, FUAFExtrapolateTowardsSettings());
	}

	// The blend ops fade the target in.
	// Anything under it that reads the total weight, like notifies, must not be faded as well.
	Graph.Update(*Transition, 0.033f);
	Graph.Update(*Transition, 0.033f);
	REQUIRE(TargetTotalWeights.Num() == 2);
	CHECK(TargetTotalWeights[0] == 1.0f);
	CHECK(TargetTotalWeights[1] == 1.0f);
}

TEST_CASE("FUAFMontageDeadBlendTransitionNode.UsesSettingsAndBlendOption", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());
	FGraphFixture Graph;

	FUAFExtrapolateTowardsSettings Frozen;
	Frozen.MaxTranslationVelocity = 0.0f;

	FUAFAnimNodePtr Transition;
	const FScopedNodeRelease Release{ Graph, { &Transition } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Transition = MakeAnimNode<FUAFMontageDeadBlendTransitionNode>(Context,
			MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationB))), MakeAnimNode<FUAFNullPoseNode>(Context),
			FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationA)), FPoseValueBundleSnapshot(Fixture.MakePose(RootTranslationB)), /*InDuration*/ 1.0f, /*InPoseDeltaTime*/ 0.033f,
			EAlphaBlendOption::HermiteCubic, Frozen);
	}

	// No translation velocity leaves the source at its newest recording.
	// The HermiteCubic curve shapes the cross-fade.
	const FVector Output = EvaluateFirstUpdate(Fixture, Graph, *Transition, RootTranslationB, RootTranslationC);
	CHECK(Output.Equals(FMath::Lerp(RootTranslationB, RootTranslationC, FAlphaBlend::AlphaToBlendOption(0.033f, EAlphaBlendOption::HermiteCubic))));
}

TEST_CASE("IUAFMontageInertializationTransitionNode.CastFindsBothTransitions", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FGraphFixture Graph;
	FUAFAnimNodePtr Inertial;
	FUAFAnimNodePtr DeadBlend;
	FUAFAnimNodePtr PlainDeadBlend;
	const FScopedNodeRelease Release{ Graph, { &Inertial, &DeadBlend, &PlainDeadBlend } };
	{
		FUAFAnimGraphUpdateContext Context = Graph.MakeContext(0.0f);
		Inertial = MakeAnimNode<FUAFMontageInertialTransitionNode>(Context,
			MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot()), MakeAnimNode<FUAFNullPoseNode>(Context),
			FPoseValueBundleSnapshot(), /*InDuration*/ 1.0f, /*InPoseDeltaTime*/ 0.033f);
		DeadBlend = MakeAnimNode<FUAFMontageDeadBlendTransitionNode>(Context,
			MakeAnimNode<FUAFReadPoseFromSnapshotNode>(Context, FPoseValueBundleSnapshot()), MakeAnimNode<FUAFNullPoseNode>(Context),
			FPoseValueBundleSnapshot(), FPoseValueBundleSnapshot(), /*InDuration*/ 1.0f, /*InPoseDeltaTime*/ 0.033f, EAlphaBlendOption::Linear, FUAFExtrapolateTowardsSettings());
		PlainDeadBlend = MakeAnimNode<FUAFDeadBlendTransitionNode>(Context, MakeAnimNode<FUAFNullPoseNode>(Context), MakeAnimNode<FUAFNullPoseNode>(Context),
			/*InDuration*/ 1.0f, EAlphaBlendOption::Linear);
	}

	CHECK(Cast<IUAFMontageInertializationTransitionNode>(Inertial) != nullptr);
	CHECK(Cast<IUAFMontageInertializationTransitionNode>(DeadBlend) != nullptr);
	CHECK(Cast<IUAFMontageInertializationTransitionNode>(PlainDeadBlend) == nullptr);

	CHECK(Cast<IUAFMontageTransitionNode>(Inertial) != nullptr);
	CHECK(Cast<IUAFMontageTransitionNode>(DeadBlend) != nullptr);

	CHECK(Cast<FUAFMontageInertialTransitionNode>(DeadBlend) == nullptr);
	CHECK(Cast<FUAFMontageDeadBlendTransitionNode>(Inertial) == nullptr);
}
