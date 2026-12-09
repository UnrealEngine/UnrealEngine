// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"

#include "Animation/Skeleton.h"
#include "Containers/ArrayView.h"
#include "EngineLogs.h"
#include "Misc/CString.h"
#include "Misc/MemStack.h"
#include "Misc/NotNull.h"
#include "ReferenceSkeleton.h"
#include "Templates/UniquePtr.h"
#include "Tests/WarnFilterScope.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonLabelBinding.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/AnimOps/UAFApplyAdditiveAnimOp.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/BlendMask/UAFAbstractBlendMask.h"
#include "UAF/BlendMask/UAFSkeletonBlendMask.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "UAFPerValueBlendTestFixture.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Tests::ApplyAdditiveBlendMask
{
	using namespace UE::UAF::Tests::PerValueBlend;

	// A transient skeleton whose bones form a chain in the given order.
	[[nodiscard]] TStrongObjectPtr<USkeleton> MakeSkeleton(TConstArrayView<FName> BoneNames)
	{
		TStrongObjectPtr<USkeleton> Skeleton(NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient));
		FReferenceSkeletonModifier Modifier(Skeleton.Get());
		for (int32 BoneIndex = 0; BoneIndex < BoneNames.Num(); ++BoneIndex)
		{
			Modifier.Add(FMeshBoneInfo(BoneNames[BoneIndex], BoneNames[BoneIndex].ToString(), BoneIndex - 1), FTransform::Identity);
		}
		return Skeleton;
	}

	// Adds the given bones to the end of the chain of the skeleton.
	void AddBones(TNotNull<USkeleton*> Skeleton, TConstArrayView<FName> BoneNames)
	{
		FReferenceSkeletonModifier Modifier(Skeleton);
		for (const FName BoneName : BoneNames)
		{
			Modifier.Add(FMeshBoneInfo(BoneName, BoneName.ToString(), Modifier.GetReferenceSkeleton().GetRawBoneNum() - 1), FTransform::Identity);
		}
	}

	// Removes the given bone, which must have no children, from the skeleton.
	void RemoveBone(TNotNull<USkeleton*> Skeleton, FName BoneName)
	{
		FReferenceSkeletonModifier Modifier(Skeleton);
		Modifier.Remove(BoneName, false);
	}

	// A live evaluator bound to the given skeleton, which applies a one unit translation additive onto an identity base.
	// The base translation is zero, so the output translation of a bone equals the weight its additive was applied with.
	// Curves and the unbound vector work the same way, with a base of zero and an additive of one.
	struct FApplyAdditiveFixture
	{
		explicit FApplyAdditiveFixture(TNotNull<USkeleton*> InSkeleton)
		{
			Binding.Reset(NewObject<UAbstractSkeletonSetBinding>(GetTransientPackage(), NAME_None, RF_Transient));
			REQUIRE(Binding->SetSkeleton(InSkeleton));

			LabelBinding.Reset(NewObject<UAbstractSkeletonLabelBinding>(GetTransientPackage(), NAME_None, RF_Transient));

			TOptional<FUAFAnimOpValueEvaluationContext> RootContext = FUAFAnimOpValueEvaluationContext::Create(Binding.Get(), LabelBinding.Get(), nullptr, NAME_None);
			REQUIRE(RootContext.IsSet());

			Evaluator = MakeUnique<FUAFAnimOpValueEvaluator>(nullptr, MoveTemp(*RootContext), 0);
		}

		[[nodiscard]] FPoseValueBundleCoWRef Apply(FUAFApplyAdditiveAnimOp& Op)
		{
			return Apply(*Evaluator, Op);
		}

		// Runs the op on any evaluator, such as one that also binds curves.
		[[nodiscard]] static FPoseValueBundleCoWRef Apply(FUAFAnimOpValueEvaluator& InEvaluator, FUAFApplyAdditiveAnimOp& Op)
		{
			FPoseValueBundleStack Base(InEvaluator.GetActiveNamedSet());
			Base.InitPoseWithValueSpace(FValueSpace(EValueSpaceType::Local));
			REQUIRE(Base.FindBoneTransforms() != nullptr);
			Base.FindBoneTransforms()->FillWithValue(FBoneTransformAnimationAttribute{ FTransform::Identity });
			FillCurves(Base, 0.0f);
			AddUnboundVector(Base, 0.0f);

			// The additive identity has a zero scale, so only the translation is applied.
			FPoseValueBundleStack Additive(InEvaluator.GetActiveNamedSet());
			Additive.InitPoseWithValueSpace(FValueSpace(EValueSpaceType::Local, true));
			REQUIRE(Additive.FindBoneTransforms() != nullptr);
			Additive.FindBoneTransforms()->FillWithValue(FBoneTransformAnimationAttribute{ FTransform(FQuat::Identity, FVector(1.0, 0.0, 0.0), FVector::ZeroVector) });
			FillCurves(Additive, 1.0f);
			AddUnboundVector(Additive, 1.0f);

			InEvaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MoveTemp(Base)));
			InEvaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MoveTemp(Additive)));
			Op.EvaluateValues(InEvaluator);

			REQUIRE(InEvaluator.GetEvaluationStack().Num() == 1);
			return InEvaluator.GetEvaluationStack().Pop();
		}

		// Sets every bound curve of the pose, when the evaluator binds any.
		static void FillCurves(FPoseValueBundle& Pose, float Value)
		{
			if (TBoundValueMap<FFloatAnimationAttribute>* Curves = Pose.GetBoundValueMaps().Find<FFloatAnimationAttribute>(FAttributeMappingKey::MakeFromTo<FFloatAnimationAttribute>()))
			{
				Curves->FillWithValue(FFloatAnimationAttribute{ Value });
			}
		}

		// Adds the unbound vector of the per-value fixture to the pose.
		static void AddUnboundVector(FPoseValueBundle& Pose, float Value)
		{
			REQUIRE(Pose.GetUnboundValueMaps().FindOrAdd<FVectorAnimationAttribute>()->Add(UnboundVectorName, FVectorAnimationAttribute{ FVector(Value, 0.0, 0.0) }));
		}

		TStrongObjectPtr<UAbstractSkeletonSetBinding> Binding;
		TStrongObjectPtr<UAbstractSkeletonLabelBinding> LabelBinding;
		TUniquePtr<FUAFAnimOpValueEvaluator> Evaluator;
	};

	// Keeps the LogAnimation messages containing the given text out of the log while in scope.
	// Every other message still reaches the log.
	struct FScopedExpectedAnimationLog
	{
		explicit FScopedExpectedAnimationLog(const TCHAR* ExpectedText)
			: WarnFilterScope([ExpectedText](const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category)
			{
				return Category == LogAnimation.GetCategoryName() && FCString::Strstr(Message, ExpectedText) != nullptr;
			})
		{
		}

	private:
		FWarnFilterScope WarnFilterScope;
	};
}

using namespace UE::UAF;
using namespace UE::UAF::Tests::ApplyAdditiveBlendMask;
using namespace UE::UAF::Tests::PerValueBlend;

// A blend mask authored on a skeleton with fewer bones than the evaluated skeleton is read through the skeleton remapping.
TEST_CASE("FUAFApplyAdditiveAnimOp.BlendMaskFromSmallerSkeleton", "[UAF][UAFAnimNode][unit][MustPass]")
{
	// FPoseValueBundleStack allocates from the thread's MemStack, which requires a live mark.
	FMemMark MemMark(FMemStack::Get());

	// Spine is mask bone 1 and target bone 2, so reading the mask by target bone index gives the wrong weights.
	const FName MaskBoneNames[] = { RootBoneName, SpineBoneName };
	const TStrongObjectPtr<USkeleton> MaskSkeleton = MakeSkeleton(MaskBoneNames);
	FSkeletonBlendMaskTable Table(MaskSkeleton.Get());
	Table.SetValue(SpineBoneName, 0.5f);
	const TStrongObjectPtr<UUAFSkeletonBlendMask> BlendMask = Table.MakeBlendMask();
	REQUIRE(BlendMask->GetSkeletonBoneWeights().Num() == 2);

	const FName BoneNames[] = { RootBoneName, PelvisBoneName, SpineBoneName, HeadBoneName };
	const TStrongObjectPtr<USkeleton> Skeleton = MakeSkeleton(BoneNames);
	FApplyAdditiveFixture Fixture(Skeleton.Get());

	FUAFApplyAdditiveAnimOp Op;
	Op.SetAdditiveWeight(0.5f);
	Op.SetBlendMask(BlendMask.Get());
	const FPoseValueBundleCoWRef OutputRef = Fixture.Apply(Op);
	const FPoseValueBundle& Output = OutputRef.Get();

	// The skeleton remapping finds the bones of the mask skeleton by name.
	// The mask does not cover the other bones, so they receive no additive.
	CHECK(GetBoneWeightB(Output, RootBoneName) == ApproxWeight(0.5));
	CHECK(GetBoneWeightB(Output, PelvisBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, SpineBoneName) == ApproxWeight(0.25));
	CHECK(GetBoneWeightB(Output, HeadBoneName) == ApproxWeight(0.0));
}

// A blend mask with up to date weights on the evaluated skeleton itself reads each bone by its own index.
TEST_CASE("FUAFApplyAdditiveAnimOp.BlendMaskFromSameSkeleton", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());

	const FName BoneNames[] = { RootBoneName, PelvisBoneName, SpineBoneName, HeadBoneName };
	const TStrongObjectPtr<USkeleton> Skeleton = MakeSkeleton(BoneNames);
	FSkeletonBlendMaskTable Table(Skeleton.Get());
	Table.SetValue(PelvisBoneName, 0.5f);
	Table.SetValue(SpineBoneName, 0.0f);
	Table.SetValue(HeadBoneName, 0.25f);
	const TStrongObjectPtr<UUAFSkeletonBlendMask> BlendMask = Table.MakeBlendMask();
	REQUIRE(BlendMask->GetSkeletonBoneWeights().Num() == 4);
	FApplyAdditiveFixture Fixture(Skeleton.Get());

	FUAFApplyAdditiveAnimOp Op;
	Op.SetAdditiveWeight(1.0f);
	Op.SetBlendMask(BlendMask.Get());
	const FPoseValueBundleCoWRef OutputRef = Fixture.Apply(Op);
	const FPoseValueBundle& Output = OutputRef.Get();

	CHECK(GetBoneWeightB(Output, RootBoneName) == ApproxWeight(1.0));
	CHECK(GetBoneWeightB(Output, PelvisBoneName) == ApproxWeight(0.5));
	CHECK(GetBoneWeightB(Output, SpineBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, HeadBoneName) == ApproxWeight(0.25));
}

// A mask value of M applies the additive at M times the additive weight, so the additive weight must be applied exactly once.
TEST_CASE("FUAFApplyAdditiveAnimOp.BlendMaskFromSameSkeletonAtHalfWeight", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());

	// This evaluator binds curves as well as bones.
	FPerValueEvaluatorFixture Fixture;
	FSkeletonBlendMaskTable Table(Fixture.Skeleton.Get());
	Table.SetValue(PelvisBoneName, 0.5f);
	Table.SetValue(SpineBoneName, 0.5f);
	Table.SetValue(HeadBoneName, 0.0f);
	Table.AddCurve(CurveWithEntryName, RootBoneName);
	Table.SetValue(CurveWithEntryName, 0.5f);
	const TStrongObjectPtr<UUAFSkeletonBlendMask> BlendMask = Table.MakeBlendMask();

	FUAFApplyAdditiveAnimOp Op;
	Op.SetAdditiveWeight(0.5f);
	Op.SetBlendMask(BlendMask.Get());
	const FPoseValueBundleCoWRef OutputRef = FApplyAdditiveFixture::Apply(*Fixture.Evaluator, Op);
	const FPoseValueBundle& Output = OutputRef.Get();

	CHECK(GetBoneWeightB(Output, RootBoneName) == ApproxWeight(0.5));
	CHECK(GetBoneWeightB(Output, PelvisBoneName) == ApproxWeight(0.25));
	CHECK(GetBoneWeightB(Output, SpineBoneName) == ApproxWeight(0.25));
	CHECK(GetBoneWeightB(Output, HeadBoneName) == ApproxWeight(0.0));
	CHECK(GetCurveWeightB(Output, CurveWithEntryName) == ApproxWeight(0.25));

	// The mask can't address unbound values, so they use the additive weight.
	CHECK(GetUnboundVectorWeightB(Output, UnboundVectorName) == ApproxWeight(0.5));
}

// Weights cached before the mask skeleton gained bones are not used, so no bone receives the additive.
TEST_CASE("FUAFApplyAdditiveAnimOp.BlendMaskWithStaleBoneWeights", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());

	const FName MaskBoneNames[] = { RootBoneName, PelvisBoneName };
	const TStrongObjectPtr<USkeleton> Skeleton = MakeSkeleton(MaskBoneNames);
	FSkeletonBlendMaskTable Table(Skeleton.Get());
	Table.SetValue(PelvisBoneName, 0.5f);
	const TStrongObjectPtr<UUAFSkeletonBlendMask> BlendMask = Table.MakeBlendMask();
	REQUIRE(BlendMask->GetSkeletonBoneWeights().Num() == 2);

	const FName AddedBoneNames[] = { SpineBoneName, HeadBoneName };
	AddBones(Skeleton.Get(), AddedBoneNames);
	REQUIRE(Skeleton->GetReferenceSkeleton().GetNum() == 4);
	REQUIRE(BlendMask->GetSkeletonBoneWeights().Num() == 2);
	FApplyAdditiveFixture Fixture(Skeleton.Get());

	FUAFApplyAdditiveAnimOp Op;
	Op.SetAdditiveWeight(1.0f);
	FScopedExpectedAnimationLog ExpectedLog(TEXT("Resave or recook the blend mask"));
	Op.SetBlendMask(BlendMask.Get());
	const FPoseValueBundleCoWRef OutputRef = Fixture.Apply(Op);
	const FPoseValueBundle& Output = OutputRef.Get();

	CHECK(GetBoneWeightB(Output, RootBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, PelvisBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, SpineBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, HeadBoneName) == ApproxWeight(0.0));
}

// Virtual bones follow the raw bones, so a raw bone added after the weights were cached takes the index of the first virtual bone.
// Its weight must not be read from the virtual bone's stale weight.
TEST_CASE("FUAFApplyAdditiveAnimOp.BlendMaskWithStaleBoneWeightsAndVirtualBones", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());

	const FName MaskBoneNames[] = { RootBoneName, PelvisBoneName };
	const TStrongObjectPtr<USkeleton> Skeleton = MakeSkeleton(MaskBoneNames);
	FName VirtualBoneName;
	REQUIRE(Skeleton->AddNewVirtualBone(RootBoneName, PelvisBoneName, VirtualBoneName));
	REQUIRE(Skeleton->GetReferenceSkeleton().FindBoneIndex(VirtualBoneName) == 2);

	FSkeletonBlendMaskTable Table(Skeleton.Get());
	Table.SetValue(VirtualBoneName, 0.75f);
	const TStrongObjectPtr<UUAFSkeletonBlendMask> BlendMask = Table.MakeBlendMask();
	REQUIRE(BlendMask->GetSkeletonBoneWeights().Num() == 3);

	const FName AddedBoneNames[] = { SpineBoneName };
	AddBones(Skeleton.Get(), AddedBoneNames);
	REQUIRE(Skeleton->GetReferenceSkeleton().FindBoneIndex(SpineBoneName) == 2);
	REQUIRE(BlendMask->GetSkeletonBoneWeights().Num() == 3);
	FApplyAdditiveFixture Fixture(Skeleton.Get());

	FUAFApplyAdditiveAnimOp Op;
	Op.SetAdditiveWeight(1.0f);
	FScopedExpectedAnimationLog ExpectedLog(TEXT("Resave or recook the blend mask"));
	Op.SetBlendMask(BlendMask.Get());
	const FPoseValueBundleCoWRef OutputRef = Fixture.Apply(Op);
	const FPoseValueBundle& Output = OutputRef.Get();

	CHECK(GetBoneWeightB(Output, RootBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, PelvisBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, SpineBoneName) == ApproxWeight(0.0));
}

// Stale weights are not used either when the mask skeleton is remapped to another evaluated skeleton.
TEST_CASE("FUAFApplyAdditiveAnimOp.BlendMaskWithStaleBoneWeightsFromOtherSkeleton", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());

	const FName MaskBoneNames[] = { RootBoneName, PelvisBoneName };
	const TStrongObjectPtr<USkeleton> MaskSkeleton = MakeSkeleton(MaskBoneNames);
	FSkeletonBlendMaskTable Table(MaskSkeleton.Get());
	Table.SetValue(PelvisBoneName, 0.5f);
	const TStrongObjectPtr<UUAFSkeletonBlendMask> BlendMask = Table.MakeBlendMask();
	REQUIRE(BlendMask->GetSkeletonBoneWeights().Num() == 2);

	const FName AddedBoneNames[] = { SpineBoneName, HeadBoneName };
	AddBones(MaskSkeleton.Get(), AddedBoneNames);
	REQUIRE(BlendMask->GetSkeletonBoneWeights().Num() == 2);

	const FName BoneNames[] = { RootBoneName, SpineBoneName, PelvisBoneName, HeadBoneName };
	const TStrongObjectPtr<USkeleton> Skeleton = MakeSkeleton(BoneNames);
	FApplyAdditiveFixture Fixture(Skeleton.Get());

	FUAFApplyAdditiveAnimOp Op;
	Op.SetAdditiveWeight(1.0f);
	FScopedExpectedAnimationLog ExpectedLog(TEXT("Resave or recook the blend mask"));
	Op.SetBlendMask(BlendMask.Get());
	const FPoseValueBundleCoWRef OutputRef = Fixture.Apply(Op);
	const FPoseValueBundle& Output = OutputRef.Get();

	CHECK(GetBoneWeightB(Output, RootBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, PelvisBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, SpineBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, HeadBoneName) == ApproxWeight(0.0));
}

// A blend mask without a skeleton has no bone weights, so no bone receives the additive.
TEST_CASE("FUAFApplyAdditiveAnimOp.BlendMaskWithoutSkeleton", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());

	const TStrongObjectPtr<UUAFSkeletonBlendMask> BlendMask(NewObject<UUAFSkeletonBlendMask>(GetTransientPackage(), NAME_None, RF_Transient));
	REQUIRE(BlendMask->GetSkeleton() == nullptr);
	REQUIRE(BlendMask->GetSkeletonBoneWeights().IsEmpty());

	const FName BoneNames[] = { RootBoneName, PelvisBoneName, SpineBoneName, HeadBoneName };
	const TStrongObjectPtr<USkeleton> Skeleton = MakeSkeleton(BoneNames);
	FApplyAdditiveFixture Fixture(Skeleton.Get());

	FUAFApplyAdditiveAnimOp Op;
	Op.SetAdditiveWeight(1.0f);
	FScopedExpectedAnimationLog ExpectedLog(TEXT("has no skeleton"));
	Op.SetBlendMask(BlendMask.Get());
	const FPoseValueBundleCoWRef OutputRef = Fixture.Apply(Op);
	const FPoseValueBundle& Output = OutputRef.Get();

	CHECK(GetBoneWeightB(Output, RootBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, PelvisBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, SpineBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, HeadBoneName) == ApproxWeight(0.0));
}

// The op logs the stale weights warning once, even when the node sets the same mask before every evaluation.
// A second warning would reach the log outside the expected log scope, and Horde flags it as a failure.
TEST_CASE("FUAFApplyAdditiveAnimOp.BlendMaskWithStaleBoneWeightsWarnsOnce", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());

	const FName MaskBoneNames[] = { RootBoneName, PelvisBoneName };
	const TStrongObjectPtr<USkeleton> Skeleton = MakeSkeleton(MaskBoneNames);
	FSkeletonBlendMaskTable Table(Skeleton.Get());
	const TStrongObjectPtr<UUAFSkeletonBlendMask> BlendMask = Table.MakeBlendMask();

	const FName AddedBoneNames[] = { SpineBoneName };
	AddBones(Skeleton.Get(), AddedBoneNames);
	REQUIRE(BlendMask->GetSkeletonBoneWeights().Num() == 2);
	FApplyAdditiveFixture Fixture(Skeleton.Get());

	FUAFApplyAdditiveAnimOp Op;
	Op.SetAdditiveWeight(1.0f);
	{
		FScopedExpectedAnimationLog ExpectedLog(TEXT("Resave or recook the blend mask"));
		Op.SetBlendMask(BlendMask.Get());
		const FPoseValueBundleCoWRef OutputRef = Fixture.Apply(Op);
		CHECK(GetBoneWeightB(OutputRef.Get(), RootBoneName) == ApproxWeight(0.0));
	}

	Op.SetBlendMask(BlendMask.Get());
	const FPoseValueBundleCoWRef OutputRef = Fixture.Apply(Op);
	CHECK(GetBoneWeightB(OutputRef.Get(), RootBoneName) == ApproxWeight(0.0));
}

// SetBlendMask checks the weights again when the node sets the same mask, so weights that stop matching their skeleton are not used from the next update.
TEST_CASE("FUAFApplyAdditiveAnimOp.BlendMaskBoneWeightsBecomeStale", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());

	const FName MaskBoneNames[] = { RootBoneName, PelvisBoneName };
	const TStrongObjectPtr<USkeleton> Skeleton = MakeSkeleton(MaskBoneNames);
	FSkeletonBlendMaskTable Table(Skeleton.Get());
	Table.SetValue(PelvisBoneName, 0.5f);
	const TStrongObjectPtr<UUAFSkeletonBlendMask> BlendMask = Table.MakeBlendMask();
	REQUIRE(BlendMask->GetSkeletonBoneWeights().Num() == 2);

	FUAFApplyAdditiveAnimOp Op;
	Op.SetAdditiveWeight(1.0f);
	Op.SetBlendMask(BlendMask.Get());
	{
		FApplyAdditiveFixture Fixture(Skeleton.Get());
		const FPoseValueBundleCoWRef OutputRef = Fixture.Apply(Op);
		CHECK(GetBoneWeightB(OutputRef.Get(), PelvisBoneName) == ApproxWeight(0.5));
	}

	const FName AddedBoneNames[] = { SpineBoneName };
	AddBones(Skeleton.Get(), AddedBoneNames);
	REQUIRE(BlendMask->GetSkeletonBoneWeights().Num() == 2);
	FApplyAdditiveFixture Fixture(Skeleton.Get());

	FScopedExpectedAnimationLog ExpectedLog(TEXT("Resave or recook the blend mask"));
	Op.SetBlendMask(BlendMask.Get());
	const FPoseValueBundleCoWRef OutputRef = Fixture.Apply(Op);
	CHECK(GetBoneWeightB(OutputRef.Get(), RootBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(OutputRef.Get(), PelvisBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(OutputRef.Get(), SpineBoneName) == ApproxWeight(0.0));
}

// Weights cached before the mask skeleton lost a bone outnumber its bones, so they are stale too.
TEST_CASE("FUAFApplyAdditiveAnimOp.BlendMaskWithStaleBoneWeightsAfterBoneRemoved", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());

	const FName BoneNames[] = { RootBoneName, PelvisBoneName, SpineBoneName, HeadBoneName };
	const TStrongObjectPtr<USkeleton> Skeleton = MakeSkeleton(BoneNames);
	FSkeletonBlendMaskTable Table(Skeleton.Get());
	Table.SetValue(PelvisBoneName, 0.5f);
	const TStrongObjectPtr<UUAFSkeletonBlendMask> BlendMask = Table.MakeBlendMask();
	REQUIRE(BlendMask->GetSkeletonBoneWeights().Num() == 4);

	RemoveBone(Skeleton.Get(), HeadBoneName);
	REQUIRE(Skeleton->GetReferenceSkeleton().GetNum() == 3);
	REQUIRE(BlendMask->GetSkeletonBoneWeights().Num() == 4);
	FApplyAdditiveFixture Fixture(Skeleton.Get());

	FUAFApplyAdditiveAnimOp Op;
	Op.SetAdditiveWeight(1.0f);

	FScopedExpectedAnimationLog ExpectedLog(TEXT("Resave or recook the blend mask"));
	Op.SetBlendMask(BlendMask.Get());
	const FPoseValueBundleCoWRef OutputRef = Fixture.Apply(Op);
	CHECK(GetBoneWeightB(OutputRef.Get(), RootBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(OutputRef.Get(), PelvisBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(OutputRef.Get(), SpineBoneName) == ApproxWeight(0.0));
}

// A valid mask or no mask replaces a stale mask, so the bones receive the additive again.
TEST_CASE("FUAFApplyAdditiveAnimOp.BlendMaskStaleThenReplacedByValidMask", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());

	const FName MaskBoneNames[] = { RootBoneName, PelvisBoneName };
	const TStrongObjectPtr<USkeleton> Skeleton = MakeSkeleton(MaskBoneNames);
	FSkeletonBlendMaskTable StaleTable(Skeleton.Get());
	const TStrongObjectPtr<UUAFSkeletonBlendMask> StaleBlendMask = StaleTable.MakeBlendMask();

	const FName AddedBoneNames[] = { SpineBoneName };
	AddBones(Skeleton.Get(), AddedBoneNames);
	REQUIRE(StaleBlendMask->GetSkeletonBoneWeights().Num() == 2);

	// The spine inherits the pelvis value.
	FSkeletonBlendMaskTable ValidTable(Skeleton.Get());
	ValidTable.SetValue(PelvisBoneName, 0.5f);
	const TStrongObjectPtr<UUAFSkeletonBlendMask> ValidBlendMask = ValidTable.MakeBlendMask();
	REQUIRE(ValidBlendMask->GetSkeletonBoneWeights().Num() == 3);
	FApplyAdditiveFixture Fixture(Skeleton.Get());

	FUAFApplyAdditiveAnimOp Op;
	Op.SetAdditiveWeight(1.0f);
	{
		FScopedExpectedAnimationLog ExpectedLog(TEXT("Resave or recook the blend mask"));
		Op.SetBlendMask(StaleBlendMask.Get());
		const FPoseValueBundleCoWRef OutputRef = Fixture.Apply(Op);
		CHECK(GetBoneWeightB(OutputRef.Get(), RootBoneName) == ApproxWeight(0.0));
	}

	{
		INFO("A valid mask applies its weights");
		Op.SetBlendMask(ValidBlendMask.Get());
		const FPoseValueBundleCoWRef OutputRef = Fixture.Apply(Op);
		CHECK(GetBoneWeightB(OutputRef.Get(), RootBoneName) == ApproxWeight(1.0));
		CHECK(GetBoneWeightB(OutputRef.Get(), PelvisBoneName) == ApproxWeight(0.5));
		CHECK(GetBoneWeightB(OutputRef.Get(), SpineBoneName) == ApproxWeight(0.5));
	}

	{
		INFO("No mask applies the additive weight to every bone");
		{
			FScopedExpectedAnimationLog ExpectedLog(TEXT("Resave or recook the blend mask"));
			Op.SetBlendMask(StaleBlendMask.Get());
		}
		Op.SetBlendMask(nullptr);
		const FPoseValueBundleCoWRef OutputRef = Fixture.Apply(Op);
		CHECK(GetBoneWeightB(OutputRef.Get(), RootBoneName) == ApproxWeight(1.0));
		CHECK(GetBoneWeightB(OutputRef.Get(), PelvisBoneName) == ApproxWeight(1.0));
		CHECK(GetBoneWeightB(OutputRef.Get(), SpineBoneName) == ApproxWeight(1.0));
	}
}

// Stale bone weights give no bone the additive, but curves still use their mask weights.
TEST_CASE("FUAFApplyAdditiveAnimOp.BlendMaskWithStaleBoneWeightsKeepsCurveWeights", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());

	const FName MaskBoneNames[] = { RootBoneName, PelvisBoneName };
	const TStrongObjectPtr<USkeleton> MaskSkeleton = MakeSkeleton(MaskBoneNames);
	FSkeletonBlendMaskTable Table(MaskSkeleton.Get());
	Table.SetValue(PelvisBoneName, 0.5f);
	Table.AddCurve(CurveWithEntryName, RootBoneName);
	Table.SetValue(CurveWithEntryName, 0.5f);
	const TStrongObjectPtr<UUAFSkeletonBlendMask> BlendMask = Table.MakeBlendMask();

	const FName AddedBoneNames[] = { SpineBoneName };
	AddBones(MaskSkeleton.Get(), AddedBoneNames);
	REQUIRE(BlendMask->GetSkeletonBoneWeights().Num() == 2);

	// This evaluator binds curves as well as bones.
	FPerValueEvaluatorFixture Fixture;

	FUAFApplyAdditiveAnimOp Op;
	Op.SetAdditiveWeight(0.5f);

	FScopedExpectedAnimationLog ExpectedLog(TEXT("Resave or recook the blend mask"));
	Op.SetBlendMask(BlendMask.Get());
	const FPoseValueBundleCoWRef OutputRef = FApplyAdditiveFixture::Apply(*Fixture.Evaluator, Op);
	const FPoseValueBundle& Output = OutputRef.Get();

	CHECK(GetBoneWeightB(Output, RootBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, PelvisBoneName) == ApproxWeight(0.0));
	CHECK(GetCurveWeightB(Output, CurveWithEntryName) == ApproxWeight(0.25));
	CHECK(GetCurveWeightB(Output, CurveWithoutEntryName) == ApproxWeight(0.0));
}

// An abstract blend mask applies each set's weight multiplied by the additive weight, while unbound values use the additive weight.
TEST_CASE("FUAFApplyAdditiveAnimOp.AbstractBlendMaskAppliesSetWeights", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());

	const FName LowerBodySetName("LowerBody");
	const FName UpperBodySetName("UpperBody");
	const FName HeadSetName("Head");

	FPerValueEvaluatorFixture Fixture({
		{ LowerBodySetName, NAME_None, { RootBoneName, PelvisBoneName } },
		{ UpperBodySetName, NAME_None, { SpineBoneName, CurveWithEntryName } },
		{ HeadSetName, UpperBodySetName, { HeadBoneName } } });

	const TStrongObjectPtr<UUAFAbstractBlendMask> BlendMask = Fixture.MakeAbstractBlendMask({
		{ LowerBodySetName, 0.0f },
		{ UpperBodySetName, 0.5f },
		{ HeadSetName, 0.5f } });

	FUAFApplyAdditiveAnimOp Op;
	Op.SetAdditiveWeight(0.5f);
	Op.SetBlendMask(BlendMask.Get());
	const FPoseValueBundleCoWRef OutputRef = FApplyAdditiveFixture::Apply(*Fixture.Evaluator, Op);
	const FPoseValueBundle& Output = OutputRef.Get();

	CHECK(GetBoneWeightB(Output, RootBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, PelvisBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, SpineBoneName) == ApproxWeight(0.25));
	CHECK(GetBoneWeightB(Output, HeadBoneName) == ApproxWeight(0.25));
	CHECK(GetCurveWeightB(Output, CurveWithEntryName) == ApproxWeight(0.25));
	CHECK(GetCurveWeightB(Output, CurveWithoutEntryName) == ApproxWeight(0.5));
	CHECK(GetUnboundVectorWeightB(Output, UnboundVectorName) == ApproxWeight(0.5));
}

// Values outside any named set keep a mask weight of 1 and receive the full additive weight.
TEST_CASE("FUAFApplyAdditiveAnimOp.AbstractBlendMaskUnboundValuesUseAdditiveWeight", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());

	const FName UpperBodySetName("UpperBody");
	FPerValueEvaluatorFixture Fixture({
		{ UpperBodySetName, NAME_None, { SpineBoneName } } });

	const TStrongObjectPtr<UUAFAbstractBlendMask> BlendMask = Fixture.MakeAbstractBlendMask({
		{ UpperBodySetName, 0.0f } });

	FUAFApplyAdditiveAnimOp Op;
	Op.SetAdditiveWeight(0.5f);
	Op.SetBlendMask(BlendMask.Get());
	const FPoseValueBundleCoWRef OutputRef = FApplyAdditiveFixture::Apply(*Fixture.Evaluator, Op);
	const FPoseValueBundle& Output = OutputRef.Get();

	CHECK(GetBoneWeightB(Output, SpineBoneName) == ApproxWeight(0.0));
	CHECK(GetBoneWeightB(Output, RootBoneName) == ApproxWeight(0.5));
	CHECK(GetBoneWeightB(Output, HeadBoneName) == ApproxWeight(0.5));
}
