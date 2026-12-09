// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"

#include "UAFAssetParameterOverrideTestUtils.h"

#include "Animation/Skeleton.h"
#include "Misc/MemStack.h"
#include "ReferenceSkeleton.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonLabelBinding.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFReadPoseFromVariableNode.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/AnimOps/UAFCopyPoseToVariableAnimOp.h"
#include "UAF/AnimOps/UAFPushPoseFromVariableAnimOp.h"
#include "UAF/ValueRuntime/IVirtualValueBundle.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "UAF/ValueRuntime/PoseValueBundleSnapshot.h"
#include "UAF/ValueRuntime/ValueBundle.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Tests::ReadPoseFromVariable
{
	// A pose variable implementation that reports when it is destroyed.
	class FDestructionProbeBundle : public IVirtualValueBundle
	{
	public:
		FDestructionProbeBundle(const FPoseValueBundle& InPose, bool& bOutDestroyed)
			: bDestroyed(bOutDestroyed)
		{
			Snapshot.SetPose(InPose);
			bDestroyed = false;
		}

		virtual ~FDestructionProbeBundle() override
		{
			bDestroyed = true;
		}

		virtual const FPoseValueBundleSnapshot* GetValueBundleSnapshot() const override
		{
			return &Snapshot;
		}

	private:
		FPoseValueBundleSnapshot Snapshot;
		bool& bDestroyed;
	};

	// An evaluator bound to a transient one bone skeleton.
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

		// Pushes a pose whose root is translated to InRootX.
		void PushPose(double InRootX)
		{
			FPoseValueBundleStack Pose(Evaluator->GetActiveNamedSet());
			Pose.InitPoseWithValueSpace(FValueSpace(EValueSpaceType::Local));

			TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Pose.FindBoneTransforms();
			REQUIRE(BoneTransforms != nullptr);
			BoneTransforms->FillWithIdentity(false);
			BoneTransforms->SetValue(FAttributeSetIndex(0), FBoneTransformAnimationAttribute{ FTransform(FVector(InRootX, 0.0, 0.0)) });

			Evaluator->GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MoveTemp(Pose)));
		}

		// Writes a pose whose root is translated to InRootX into InVariable, as Write Pose To Variable does.
		void WritePose(FUAFValueBundle& InVariable, double InRootX)
		{
			PushPose(InRootX);

			FUAFCopyPoseToVariableAnimOp CopyOp;
			CopyOp.SetOutputPose(&InVariable);
			CopyOp.EvaluateValues(*Evaluator);

			static_cast<void>(Evaluator->GetEvaluationStack().Pop());
		}

		// Writes a pose whose root is translated to InRootX into InVariable, held by a probe that sets bOutDestroyed when it is freed.
		void WriteProbePose(FUAFValueBundle& InVariable, double InRootX, bool& bOutDestroyed)
		{
			PushPose(InRootX);
			const FPoseValueBundleCoWRef Pose = Evaluator->GetEvaluationStack().Pop();
			InVariable.SetAs<FDestructionProbeBundle>(Pose.Get(), bOutDestroyed);
		}

		// Pops the top pose and returns its root translation, or unset for the reference pose.
		TOptional<double> PopRootX()
		{
			REQUIRE(Evaluator->GetEvaluationStack().Num() > 0);
			const FPoseValueBundleCoWRef Pushed = Evaluator->GetEvaluationStack().Pop();
			if (Pushed.Get().IsEmpty())
			{
				return {};
			}

			const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Pushed.Get().FindBoneTransforms();
			REQUIRE(BoneTransforms != nullptr);
			return BoneTransforms->GetValue(FAttributeSetIndex(0)).Value.GetTranslation().X;
		}
	};

	// A Read Pose From Variable node over a host with one Internal pose variable, named Pose.
	struct FReadNodeGraph : public AssetParameterOverrideTests::FOverrideTestGraph
	{
		UUAFSharedVariables* HostAsset = nullptr;

		// Builds the node so it reads the host variable named InVariableName.
		void BuildReader(FName InVariableName)
		{
			HostAsset = MakeHost({ { TEXT("Pose"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Internal, FUAFValueBundle::StaticStruct() } });
			Host.InitializeFromAsset(HostAsset, nullptr);

			FUAFReadPoseFromVariableNodeDesc ReadDesc;
			ReadDesc.PoseVariable = FAnimNextVariableReference::FromName(InVariableName, HostAsset);
			RootDesc = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFReadPoseFromVariableNodeDesc>(ReadDesc);
			Build();
		}

		// Updates the node with InVariablesOwner and returns its AnimOps.
		TArray<FUAFAnimOp*> UpdateReader(FUAFAssetInstance* InVariablesOwner)
		{
			FUAFAnimGraphUpdateContext Context(nullptr, InVariablesOwner, GCReferences, 0.0f);
			return UpdateGraph(Context, *Root);
		}

		FUAFValueBundle* AccessPoseVariable()
		{
			FUAFValueBundle* Variable = nullptr;
			Host.AccessVariable<FUAFValueBundle>(FAnimNextVariableReference::FromName(TEXT("Pose"), HostAsset), [&Variable](FUAFValueBundle& InVariable)
				{
					Variable = &InVariable;
				});
			return Variable;
		}
	};
}

using namespace UE::UAF;
using namespace UE::UAF::Tests::ReadPoseFromVariable;

TEST_CASE("FUAFPushPoseFromVariableAnimOp.PushesPoseWrittenEarlierInThePass", "[UAF][UAFAnimNode][unit][MustPass]")
{
	// FPoseValueBundleStack allocates from the thread's MemStack, which requires a live mark.
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FUAFValueBundle Variable;
	Fixture.WritePose(Variable, 1.0);

	// Both readers are set up before the pass, as the node does in PreUpdate.
	FUAFPushPoseFromVariableAnimOp FirstReadOp;
	FirstReadOp.SetPoseVariable(&Variable);
	FUAFPushPoseFromVariableAnimOp SecondReadOp;
	SecondReadOp.SetPoseVariable(&Variable);

	Fixture.WritePose(Variable, 2.0);

	FirstReadOp.EvaluateValues(*Fixture.Evaluator);
	CHECK(Fixture.PopRootX().Get(-1.0) == 2.0);

	SecondReadOp.EvaluateValues(*Fixture.Evaluator);
	CHECK(Fixture.PopRootX().Get(-1.0) == 2.0);
}

TEST_CASE("FUAFPushPoseFromVariableAnimOp.PushedPoseOutlivesALaterWrite", "[UAF][UAFAnimNode][unit][MustPass]")
{
	// A writer later in the pass replaces the variable's implementation while the pushed pose is still on the stack.
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	bool bProbeDestroyed = false;
	FUAFValueBundle Variable;
	Fixture.WriteProbePose(Variable, 1.0, bProbeDestroyed);

	FUAFPushPoseFromVariableAnimOp ReadOp;
	ReadOp.SetPoseVariable(&Variable);
	ReadOp.EvaluateValues(*Fixture.Evaluator);

	Fixture.WritePose(Variable, 2.0);
	REQUIRE_FALSE(bProbeDestroyed);
	CHECK(Fixture.PopRootX().Get(-1.0) == 1.0);

	// The next PreUpdate resets the op, which releases the pose it kept.
	ReadOp.SetPoseVariable(nullptr);
	CHECK(bProbeDestroyed);
}

TEST_CASE("FUAFPushPoseFromVariableAnimOp.NoVariablePushesRefPose", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FUAFPushPoseFromVariableAnimOp ReadOp;

	SECTION("No variable set")
	{
		ReadOp.EvaluateValues(*Fixture.Evaluator);
		CHECK_FALSE(Fixture.PopRootX().IsSet());
	}

	SECTION("Variable holds the reference pose")
	{
		FUAFValueBundle Variable;
		ReadOp.SetPoseVariable(&Variable);
		ReadOp.EvaluateValues(*Fixture.Evaluator);
		CHECK_FALSE(Fixture.PopRootX().IsSet());
	}
}

TEST_CASE("FUAFReadPoseFromVariableNode.ReadsPoseWrittenAfterTheUpdate", "[UAF][UAFAnimNode][unit][MustPass]")
{
	// Every node updates before any AnimOp evaluates, so a Write Pose To Variable earlier in the pass writes after the reader's PreUpdate.
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FReadNodeGraph Graph;
	Graph.BuildReader(TEXT("Pose"));

	FUAFValueBundle* Variable = Graph.AccessPoseVariable();
	REQUIRE(Variable != nullptr);
	Fixture.WritePose(*Variable, 1.0);

	const TArray<FUAFAnimOp*> AnimOps = Graph.UpdateReader(&Graph.Host);

	Fixture.WritePose(*Variable, 2.0);

	EvaluateAnimOpValues(*Fixture.Evaluator, AnimOps);
	CHECK(Fixture.PopRootX().Get(-1.0) == 2.0);
}

TEST_CASE("FUAFReadPoseFromVariableNode.UnresolvedVariablePushesRefPose", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FReadNodeGraph Graph;
	Graph.BuildReader(TEXT("Missing"));

	FUAFValueBundle* Variable = Graph.AccessPoseVariable();
	REQUIRE(Variable != nullptr);
	Fixture.WritePose(*Variable, 1.0);

	EvaluateAnimOpValues(*Fixture.Evaluator, Graph.UpdateReader(&Graph.Host));
	CHECK_FALSE(Fixture.PopRootX().IsSet());
}

TEST_CASE("FUAFReadPoseFromVariableNode.NoVariablesOwnerPushesRefPose", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FReadNodeGraph Graph;
	Graph.BuildReader(TEXT("Pose"));

	FUAFValueBundle* Variable = Graph.AccessPoseVariable();
	REQUIRE(Variable != nullptr);
	Fixture.WritePose(*Variable, 1.0);

	// A pose resolved in an earlier update must not leak into an update without a variables owner.
	EvaluateAnimOpValues(*Fixture.Evaluator, Graph.UpdateReader(&Graph.Host));
	CHECK(Fixture.PopRootX().Get(-1.0) == 1.0);

	EvaluateAnimOpValues(*Fixture.Evaluator, Graph.UpdateReader(nullptr));
	CHECK_FALSE(Fixture.PopRootX().IsSet());
}
