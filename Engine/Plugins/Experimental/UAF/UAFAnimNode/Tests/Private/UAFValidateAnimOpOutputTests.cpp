// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestHarness.h"

#include "Animation/Skeleton.h"
#include "HAL/IConsoleManager.h"
#include "Misc/MemStack.h"
#include "ReferenceSkeleton.h"
#include "Tests/EnsureScope.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonLabelBinding.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/AnimOpCore/UAFAnimOpArrayView.h"
#include "UAF/AnimOpCore/UAFAnimOpTuple.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/AnimOps/UAFBlendAccumulateAnimOp.h"
#include "UAF/AnimOps/UAFBlendOverwriteAnimOp.h"
#include "UAF/AnimOps/UAFNormalizeAnimOp.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>

// The evaluator only validates AnimOp outputs when values are validated
#if UE_UAF_VALIDATE_MAPPED_VALUES

namespace UE::UAF::Tests::ValidateAnimOpOutput
{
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
	};

	enum class ERootTransform : uint8
	{
		Identity,
		Rotated,
		NaN,
		Unnormalized,
	};

	// Pushes an identity pose with the specified root transform
	// bAllowUnnormalized mirrors a partial blend op, which declares that it produces unnormalized rotations
	template <ERootTransform RootTransformType, bool bAllowUnnormalized = false>
	struct TPushPoseAnimOp : public FUAFAnimOp
	{
		UAF_DECLARE_ANIMOP(TPushPoseAnimOp)

		static constexpr bool bProducesUnnormalizedRotations = bAllowUnnormalized;

		TPushPoseAnimOp()
			: FUAFAnimOp(0, 1)
		{
			InitializeAs<TPushPoseAnimOp>();
		}

		virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override
		{
			FPoseValueBundleStack Pose(Evaluator.GetActiveNamedSet());
			Pose.InitPoseWithValueSpace(FValueSpace(EValueSpaceType::Local));

			TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Pose.FindBoneTransforms();
			REQUIRE(BoneTransforms != nullptr);
			REQUIRE(BoneTransforms->Num() > 0);

			BoneTransforms->FillWithIdentity(false);

			FBoneTransformAnimationAttribute RootTransform;
			switch (RootTransformType)
			{
			case ERootTransform::Identity:
				RootTransform.Value = FTransform::Identity;
				break;
			case ERootTransform::Rotated:
				RootTransform.Value = FTransform(FQuat(0.0, 1.0, 0.0, 0.0), FVector::ZeroVector, FVector(1.0));
				break;
			case ERootTransform::NaN:
				RootTransform.Value = FTransform(FQuat::Identity, FVector(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0), FVector(1.0));
				break;
			case ERootTransform::Unnormalized:
				RootTransform.Value = FTransform(FQuat(0.2, 0.5, 0.3, 0.1), FVector::ZeroVector, FVector(1.0));
				break;
			}
			BoneTransforms->SetValue(FAttributeSetIndex(0), RootTransform);

			Evaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MoveTemp(Pose)));
		}
	};

	using FPushFinitePoseAnimOp = TPushPoseAnimOp<ERootTransform::Identity>;
	using FPushRotatedPoseAnimOp = TPushPoseAnimOp<ERootTransform::Rotated>;
	using FPushNaNPoseAnimOp = TPushPoseAnimOp<ERootTransform::NaN>;
	using FPushUnnormalizedPoseAnimOp = TPushPoseAnimOp<ERootTransform::Unnormalized>;
	using FPushAllowedUnnormalizedPoseAnimOp = TPushPoseAnimOp<ERootTransform::Unnormalized, true>;

	// Leaves its input on the stack as-is
	struct FPassThroughAnimOp : public FUAFAnimOp
	{
		UAF_DECLARE_ANIMOP(FPassThroughAnimOp)

		FPassThroughAnimOp()
			: FUAFAnimOp(1, 1)
		{
			InitializeAs<FPassThroughAnimOp>();
		}

		virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override
		{
		}
	};
}

TEST_CASE("FUAFAnimOpValueEvaluator.ValidateAnimOpOutput.FinitePoseIsValid", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Tests::ValidateAnimOpOutput;

	// FPoseValueBundleStack allocates from the thread's MemStack, which requires a live mark
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FPushFinitePoseAnimOp PushOp;
	PushOp.EvaluateValues(*Fixture.Evaluator);
	Fixture.Evaluator->ValidateAnimOpOutput(PushOp);

	CHECK(Fixture.Evaluator->GetFirstInvalidAnimOp() == nullptr);
}

TEST_CASE("FUAFAnimOpValueEvaluator.ValidateAnimOpOutput.NaNPoseReportsAnimOp", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Tests::ValidateAnimOpOutput;

	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	// The ensure only fires once per process, so tests check the reported AnimOp and swallow the ensure
	FEnsureScope EnsureScope;

	FPushNaNPoseAnimOp PushOp;
	PushOp.EvaluateValues(*Fixture.Evaluator);
	Fixture.Evaluator->ValidateAnimOpOutput(PushOp);

	CHECK(Fixture.Evaluator->GetFirstInvalidAnimOp() == &PushOp);

	// The NaN is still on the stack, a later AnimOp must not replace the first report
	FPassThroughAnimOp PassThroughOp;
	PassThroughOp.EvaluateValues(*Fixture.Evaluator);
	Fixture.Evaluator->ValidateAnimOpOutput(PassThroughOp);

	CHECK(Fixture.Evaluator->GetFirstInvalidAnimOp() == &PushOp);
}

TEST_CASE("FUAFAnimOpValueEvaluator.ValidateAnimOpOutput.ArrayViewReportsInnerAnimOp", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Tests::ValidateAnimOpOutput;

	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FEnsureScope EnsureScope;

	FPushFinitePoseAnimOp FiniteOp;
	FPushNaNPoseAnimOp NaNOp;
	FPassThroughAnimOp PassThroughOp;
	FUAFAnimOp* AnimOps[] = { &FiniteOp, &NaNOp, &PassThroughOp };
	FUAFAnimOpArrayView ArrayView = FUAFAnimOpArrayView::Make(AnimOps);

	// Evaluate the array view the way the outer loop does
	ArrayView.EvaluateValues(*Fixture.Evaluator);
	Fixture.Evaluator->ValidateAnimOpOutput(ArrayView);

	CHECK(Fixture.Evaluator->GetFirstInvalidAnimOp() == &NaNOp);
}

TEST_CASE("FUAFAnimOpValueEvaluator.ValidateAnimOpOutput.TupleReportsInnerAnimOp", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Tests::ValidateAnimOpOutput;

	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FEnsureScope EnsureScope;

	TUAFAnimOpTuple<FPushFinitePoseAnimOp, FPushNaNPoseAnimOp, FPassThroughAnimOp> Tuple;

	// Evaluate the tuple the way the outer loop does
	Tuple.EvaluateValues(*Fixture.Evaluator);
	Fixture.Evaluator->ValidateAnimOpOutput(Tuple);

	CHECK(Fixture.Evaluator->GetFirstInvalidAnimOp() == &Tuple.Get<1>());
}

TEST_CASE("FUAFAnimOpValueEvaluator.ValidateAnimOpOutput.UnnormalizedPoseReportsAnimOp", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Tests::ValidateAnimOpOutput;

	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FEnsureScope EnsureScope;

	FPushUnnormalizedPoseAnimOp PushOp;
	PushOp.EvaluateValues(*Fixture.Evaluator);
	Fixture.Evaluator->ValidateAnimOpOutput(PushOp);

	CHECK(Fixture.Evaluator->GetFirstInvalidAnimOp() == &PushOp);
}

TEST_CASE("FUAFAnimOpValueEvaluator.ValidateAnimOpOutput.UnnormalizedTraitOnlyCoversDeclaringAnimOp", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Tests::ValidateAnimOpOutput;

	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FEnsureScope EnsureScope;

	FPushAllowedUnnormalizedPoseAnimOp PushOp;
	PushOp.EvaluateValues(*Fixture.Evaluator);
	Fixture.Evaluator->ValidateAnimOpOutput(PushOp);

	CHECK(Fixture.Evaluator->GetFirstInvalidAnimOp() == nullptr);

	// The next AnimOp does not declare the trait, the same non-normalized pose is now reported
	FPassThroughAnimOp PassThroughOp;
	PassThroughOp.EvaluateValues(*Fixture.Evaluator);
	Fixture.Evaluator->ValidateAnimOpOutput(PassThroughOp);

	CHECK(Fixture.Evaluator->GetFirstInvalidAnimOp() == &PassThroughOp);
}

TEST_CASE("FUAFAnimOpValueEvaluator.ValidateAnimOpOutput.PartialBlendAnimOpsDeclareUnnormalizedRotations", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Tests::ValidateAnimOpOutput;

	CHECK(FUAFBlendOverwriteAnimOp().ProducesUnnormalizedRotations());
	CHECK(FUAFBlendAccumulateAnimOp().ProducesUnnormalizedRotations());

	// Other AnimOps and AnimOp lists keep the default
	CHECK_FALSE(FUAFNormalizeAnimOp().ProducesUnnormalizedRotations());
	CHECK_FALSE(FPassThroughAnimOp().ProducesUnnormalizedRotations());
	CHECK_FALSE(FUAFAnimOpArrayView().ProducesUnnormalizedRotations());
	CHECK_FALSE((TUAFAnimOpTuple<FUAFBlendOverwriteAnimOp, FUAFBlendAccumulateAnimOp>().ProducesUnnormalizedRotations()));
}

TEST_CASE("FUAFAnimOpValueEvaluator.ValidateAnimOpOutput.PartialBlendFollowedByNormalizeIsValid", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Tests::ValidateAnimOpOutput;

	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FEnsureScope EnsureScope;

	// The same AnimOp chain the blend space uses for an N-way blend
	// The partial weighted sums hold non-normalized rotations until the normalize AnimOp runs
	FPushFinitePoseAnimOp PushPoseA;
	FPushRotatedPoseAnimOp PushPoseB;
	FUAFBlendOverwriteAnimOp OverwriteOp;
	OverwriteOp.SetScaleFactor(0.5f);
	FUAFBlendAccumulateAnimOp AccumulateOp;
	AccumulateOp.SetScaleFactor(0.5f);
	FUAFNormalizeAnimOp NormalizeOp;

	FUAFAnimOp* AnimOps[] = { &PushPoseA, &OverwriteOp, &PushPoseB, &AccumulateOp, &NormalizeOp };
	FUAFAnimOpArrayView ArrayView = FUAFAnimOpArrayView::Make(AnimOps);

	ArrayView.EvaluateValues(*Fixture.Evaluator);
	Fixture.Evaluator->ValidateAnimOpOutput(ArrayView);

	CHECK(Fixture.Evaluator->GetFirstInvalidAnimOp() == nullptr);
	REQUIRE(Fixture.Evaluator->GetEvaluationStack().Num() == 1);
}

TEST_CASE("FUAFAnimOpValueEvaluator.ValidateAnimOpOutput.PartialBlendWithoutNormalizeReportsComposite", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Tests::ValidateAnimOpOutput;

	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FEnsureScope EnsureScope;

	FPushFinitePoseAnimOp PushPoseA;
	FPushRotatedPoseAnimOp PushPoseB;
	FUAFBlendOverwriteAnimOp OverwriteOp;
	OverwriteOp.SetScaleFactor(0.5f);
	FUAFBlendAccumulateAnimOp AccumulateOp;
	AccumulateOp.SetScaleFactor(0.5f);

	FUAFAnimOp* AnimOps[] = { &PushPoseA, &OverwriteOp, &PushPoseB, &AccumulateOp };
	FUAFAnimOpArrayView ArrayView = FUAFAnimOpArrayView::Make(AnimOps);

	// The inner AnimOps are exempt, but the array view leaves a partial sum for the AnimOps that follow
	ArrayView.EvaluateValues(*Fixture.Evaluator);
	Fixture.Evaluator->ValidateAnimOpOutput(ArrayView);

	CHECK(Fixture.Evaluator->GetFirstInvalidAnimOp() == &ArrayView);
}

TEST_CASE("FUAFAnimOpValueEvaluator.ValidateAnimOpOutput.NestedListEndingOnPartialBlendReportsInnerList", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Tests::ValidateAnimOpOutput;

	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FEnsureScope EnsureScope;

	FPushFinitePoseAnimOp PushPoseA;
	FPushRotatedPoseAnimOp PushPoseB;
	FUAFBlendOverwriteAnimOp OverwriteOp;
	OverwriteOp.SetScaleFactor(0.5f);
	FUAFBlendAccumulateAnimOp AccumulateOp;
	AccumulateOp.SetScaleFactor(0.5f);

	FUAFAnimOp* InnerAnimOps[] = { &PushPoseA, &OverwriteOp, &PushPoseB, &AccumulateOp };
	FUAFAnimOpArrayView InnerArrayView = FUAFAnimOpArrayView::Make(InnerAnimOps);
	FUAFAnimOp* OuterAnimOps[] = { &InnerArrayView };
	FUAFAnimOpArrayView OuterArrayView = FUAFAnimOpArrayView::Make(OuterAnimOps);

	// The outer list validates the inner list, which ends on a partial sum
	OuterArrayView.EvaluateValues(*Fixture.Evaluator);
	Fixture.Evaluator->ValidateAnimOpOutput(OuterArrayView);

	CHECK(Fixture.Evaluator->GetFirstInvalidAnimOp() == &InnerArrayView);
}

namespace UE::UAF::Tests::ValidateAnimOpOutput
{
	// Does not implement EvaluateValues
	struct FNoValuesAnimOp : public FUAFAnimOp
	{
		UAF_DECLARE_ANIMOP(FNoValuesAnimOp)

		FNoValuesAnimOp()
			: FUAFAnimOp(0, 0)
		{
			InitializeAs<FNoValuesAnimOp>();
		}
	};
}

TEST_CASE("FUAFAnimOpValueEvaluator.ValidateAnimOpOutput.AnimOpWithoutValuesIsSkipped", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Tests::ValidateAnimOpOutput;

	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FEnsureScope EnsureScope;

	// An exempt AnimOp leaves a non-normalized pose on top of the stack
	FPushAllowedUnnormalizedPoseAnimOp PushOp;
	PushOp.EvaluateValues(*Fixture.Evaluator);
	Fixture.Evaluator->ValidateAnimOpOutput(PushOp);

	// An AnimOp without values did not produce that pose, so it is not validated
	FNoValuesAnimOp NoValuesOp;
	REQUIRE_FALSE(NoValuesOp.HasEvaluateValues());
	Fixture.Evaluator->ValidateAnimOpOutput(NoValuesOp);

	CHECK(Fixture.Evaluator->GetFirstInvalidAnimOp() == nullptr);
}

TEST_CASE("FUAFAnimOpValueEvaluator.ValidateAnimOpOutput.CVarDisablesValidation", "[UAF][UAFAnimNode][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Tests::ValidateAnimOpOutput;

	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("UAF.ValidateAnimOpOutput"));
	REQUIRE(CVar != nullptr);

	const bool bWasEnabled = CVar->GetBool();
	ON_SCOPE_EXIT{ CVar->Set(bWasEnabled, ECVF_SetByCode); };
	CVar->Set(false, ECVF_SetByCode);

	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FEnsureScope EnsureScope;

	FPushNaNPoseAnimOp PushOp;
	PushOp.EvaluateValues(*Fixture.Evaluator);
	Fixture.Evaluator->ValidateAnimOpOutput(PushOp);

	CHECK(Fixture.Evaluator->GetFirstInvalidAnimOp() == nullptr);
}

#endif
