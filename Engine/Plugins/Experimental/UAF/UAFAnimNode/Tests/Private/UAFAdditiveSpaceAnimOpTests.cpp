// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"

#include "AlphaBlend.h"
#include "Animation/Skeleton.h"
#include "EngineLogs.h"
#include "Misc/CString.h"
#include "Misc/MemStack.h"
#include "ReferenceSkeleton.h"
#include "Tests/WarnFilterScope.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonLabelBinding.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFMakeAndCacheAdditivePoseNode.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/AnimOps/Montage/UAFPerBoneApplyAdditiveAnimOp.h"
#include "UAF/AnimOps/Montage/UAFPerBoneBlendAnimOp.h"
#include "UAF/AnimOps/UAFApplyAdditiveAnimOp.h"
#include "UAF/AnimOps/UAFBlendAccumulateAnimOp.h"
#include "UAF/AnimOps/UAFBlendTwoAnimOp.h"
#include "UAF/AnimOps/UAFMakeDynamicAdditiveAnimOp.h"
#include "UAF/AnimOps/UAFPopAndCachePoseAnimOp.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/BlendMask/UAFSkeletonBlendMask.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "UAF/ValueRuntime/Transformers/BoneSpace.h"
#include "UAFPerValueBlendTestFixture.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Tests::AdditiveSpace
{
	// Float32 bone transform formats compute in single precision.
	constexpr float AdditiveSpaceTolerance = 1.0e-4f;

	// Built on first use, the engine axis constants these depend on are not guaranteed to be initialized before namespace scope objects of this translation unit.
	struct FAdditiveTestValues
	{
		FQuat Yaw90 = FQuat(FVector::ZAxisVector, UE_HALF_PI);
		FQuat Yaw30 = FQuat(FVector::ZAxisVector, UE_PI / 6.0);
		FQuat Pitch20 = FQuat(FVector::YAxisVector, UE_PI / 9.0);
		FQuat Pitch10 = FQuat(FVector::YAxisVector, UE_PI / 18.0);

		FTransform PelvisLocal = FTransform(FQuat(FVector::ZAxisVector, 0.3), FVector(0.0, 0.0, 90.0));
		FTransform SpineLocal = FTransform(FQuat(FVector::YAxisVector, 0.2), FVector(10.0, 0.0, 0.0));
		FTransform PelvisSourceLocal = FTransform(Pitch20 * PelvisLocal.GetRotation(), PelvisLocal.GetTranslation());
	};

	const FAdditiveTestValues& GetTestValues()
	{
		static const FAdditiveTestValues Values;
		return Values;
	}

	// An evaluator bound to a transient Root > Pelvis > Spine skeleton.
	struct FEvaluatorFixture
	{
		TStrongObjectPtr<USkeleton> Skeleton;
		TStrongObjectPtr<UAbstractSkeletonSetBinding> Binding;
		TStrongObjectPtr<UAbstractSkeletonLabelBinding> LabelBinding;
		TUniquePtr<FUAFAnimOpValueEvaluator> Evaluator;

		FAttributeSetIndex RootIndex;
		FAttributeSetIndex PelvisIndex;
		FAttributeSetIndex SpineIndex;

		bool Setup()
		{
			const FAdditiveTestValues& Values = GetTestValues();

			Skeleton.Reset(NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient));
			{
				FReferenceSkeletonModifier Modifier(Skeleton.Get());
				Modifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
				Modifier.Add(FMeshBoneInfo(TEXT("Pelvis"), TEXT("Pelvis"), 0), Values.PelvisLocal);
				Modifier.Add(FMeshBoneInfo(TEXT("Spine"), TEXT("Spine"), 1), Values.SpineLocal);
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

			const FTypedSetSchema* BoneSet = Evaluator->GetActiveNamedSet().FindTypedSet<FBoneTransformAnimationAttribute>();
			if (BoneSet == nullptr)
			{
				return false;
			}

			RootIndex = BoneSet->FindIndex(TEXT("Root"));
			PelvisIndex = BoneSet->FindIndex(TEXT("Pelvis"));
			SpineIndex = BoneSet->FindIndex(TEXT("Spine"));
			return RootIndex.IsValid() && RootIndex.GetInt() == 0 && PelvisIndex.IsValid() && SpineIndex.IsValid();
		}

		FPoseValueBundleStack MakeLocalPose(const FTransform& Root, const FTransform& Pelvis, const FTransform& Spine) const
		{
			FPoseValueBundleStack Pose(Evaluator->GetActiveNamedSet());
			Pose.InitPoseWithValueSpace(FValueSpace(EValueSpaceType::Local));

			TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Pose.FindBoneTransforms();
			REQUIRE(BoneTransforms != nullptr);
			BoneTransforms->SetValue(RootIndex, FBoneTransformAnimationAttribute{ Root });
			BoneTransforms->SetValue(PelvisIndex, FBoneTransformAnimationAttribute{ Pelvis });
			BoneTransforms->SetValue(SpineIndex, FBoneTransformAnimationAttribute{ Spine });
			return Pose;
		}

		FPoseValueBundleStack MakeBasePose(const FTransform& Root) const
		{
			return MakeLocalPose(Root, GetTestValues().PelvisLocal, GetTestValues().SpineLocal);
		}

		// Runs the op over the inputs already on the stack and pops its single output.
		template<typename OpType>
		FPoseValueBundleCoWRef Run(OpType& Op)
		{
			Op.EvaluateValues(*Evaluator);

			REQUIRE(Evaluator->GetEvaluationStack().Num() == 1);
			return Evaluator->GetEvaluationStack().Pop();
		}

		template<typename OpType>
		FPoseValueBundleCoWRef Run(OpType& Op, FPoseValueBundleCoWRef&& InputA, FPoseValueBundleCoWRef&& InputB)
		{
			Evaluator->GetEvaluationStack().Push(MoveTemp(InputA));
			Evaluator->GetEvaluationStack().Push(MoveTemp(InputB));
			return Run(Op);
		}

		FPoseValueBundleCoWRef MakeAdditive(EUAFAdditiveSpace Space, FPoseValueBundleStack&& Base, FPoseValueBundleStack&& Source)
		{
			FUAFMakeDynamicAdditiveAnimOp MakeOp;
			MakeOp.SetAdditiveSpace(Space);
			return Run(MakeOp, FPoseValueBundleCoWRef::MakeFrom(MoveTemp(Base)), FPoseValueBundleCoWRef::MakeFrom(MoveTemp(Source)));
		}

		// Additive holding a Pitch20 pelvis delta, made from inputs with identity roots.
		FPoseValueBundleCoWRef MakePelvisPitchAdditive(EUAFAdditiveSpace Space)
		{
			const FAdditiveTestValues& Values = GetTestValues();
			return MakeAdditive(Space,
				MakeLocalPose(FTransform::Identity, Values.PelvisLocal, Values.SpineLocal),
				MakeLocalPose(FTransform::Identity, Values.PelvisSourceLocal, Values.SpineLocal));
		}

		// Root space additive made from inputs whose roots differ, so the raw delta holds a root rotation, translation and scale.
		FPoseValueBundleCoWRef MakeRootSpaceAdditiveWithRootDelta()
		{
			const FAdditiveTestValues& Values = GetTestValues();
			return MakeAdditive(EUAFAdditiveSpace::Root,
				MakeLocalPose(FTransform::Identity, Values.PelvisLocal, Values.SpineLocal),
				MakeLocalPose(FTransform(Values.Yaw30, FVector(20.0, 0.0, 0.0), FVector(2.0)), Values.PelvisSourceLocal, Values.SpineLocal));
		}

		// Root space additive that keeps a root delta, as a producer that does not discard it would make.
		FPoseValueBundleStack MakeHandBuiltRootSpaceAdditive() const
		{
			const FAdditiveTestValues& Values = GetTestValues();
			FPoseValueBundleStack Additive(Evaluator->GetActiveNamedSet());
			Additive.InitPoseWithValueSpace(FValueSpace(EMixedSpaceFlags::RootRotation, true));
			Additive.FindBoneTransforms()->SetValue(RootIndex, FBoneTransformAnimationAttribute{ FTransform(Values.Yaw30, FVector(20.0, 0.0, 0.0), FVector(1.0)) });
			Additive.FindBoneTransforms()->SetValue(PelvisIndex, FBoneTransformAnimationAttribute{ FTransform(Values.Pitch20, FVector::ZeroVector, FVector::ZeroVector) });
			return Additive;
		}
	};

	FTransform GetBone(const FPoseValueBundle& Pose, FAttributeSetIndex BoneIndex)
	{
		const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Pose.FindBoneTransforms();
		REQUIRE(BoneTransforms != nullptr);
		return BoneTransforms->GetValue(BoneIndex).Value;
	}

	bool AreTransformsEqual(const FTransform& A, const FTransform& B)
	{
		return A.GetRotation().Equals(B.GetRotation(), AdditiveSpaceTolerance)
			&& A.GetTranslation().Equals(B.GetTranslation(), AdditiveSpaceTolerance)
			&& A.GetScale3D().Equals(B.GetScale3D(), AdditiveSpaceTolerance);
	}

	bool IsRotationEqual(const FPoseValueBundle& Pose, FAttributeSetIndex BoneIndex, const FQuat& Expected)
	{
		return GetBone(Pose, BoneIndex).GetRotation().Equals(Expected, AdditiveSpaceTolerance);
	}

	// The additive identity has a zero scale, so applying it leaves the scale of the base unchanged.
	bool IsAdditiveIdentity(const FPoseValueBundle& Pose)
	{
		const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Pose.FindBoneTransforms();
		REQUIRE(BoneTransforms != nullptr);

		const FTransform AdditiveIdentity(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector);
		for (FAttributeSetIndex BoneIndex(0); BoneIndex < BoneTransforms->Num(); ++BoneIndex)
		{
			if (!AreTransformsEqual(BoneTransforms->GetValue(BoneIndex).Value, AdditiveIdentity))
			{
				return false;
			}
		}
		return true;
	}

	// Local space additive on the named set of the per-value fixture.
	// It adds Value to the X translation of every bone, to every curve and to the unbound vector.
	// Applied onto a pose of zeroes, each value then equals the weight it received.
	FPoseValueBundleStack MakePerValueAdditive(const PerValueBlend::FPerValueEvaluatorFixture& Fixture, float Value)
	{
		FPoseValueBundleStack Additive(Fixture.Evaluator->GetActiveNamedSet());
		Additive.InitPoseWithValueSpace(FValueSpace(EValueSpaceType::Local, true));

		TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Additive.FindBoneTransforms();
		REQUIRE(BoneTransforms != nullptr);
		BoneTransforms->FillWithValue(FBoneTransformAnimationAttribute{ FTransform(FQuat::Identity, FVector(Value, 0.0, 0.0), FVector::ZeroVector) });

		TBoundValueMap<FFloatAnimationAttribute>* Curves = Additive.FindFloatCurves();
		REQUIRE(Curves != nullptr);
		Curves->FillWithValue(FFloatAnimationAttribute{ Value });

		REQUIRE(Additive.GetUnboundValueMaps().FindOrAdd<FVectorAnimationAttribute>()->Add(PerValueBlend::UnboundVectorName, FVectorAnimationAttribute{ FVector(Value, 0.0, 0.0) }));
		return Additive;
	}

	// Keeps the LogAnimation messages containing the given text out of the log while in scope, expected ones would fail the Horde job.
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
using namespace UE::UAF::Tests::AdditiveSpace;
namespace PerValueBlend = UE::UAF::Tests::PerValueBlend;

TEST_CASE("FUAFMakeDynamicAdditiveAnimOp.OutputSpaceMatchesAdditiveSpace", "[UAF][UAFAnimNode][unit][MustPass]")
{
	// FPoseValueBundleStack allocates from the thread's MemStack, which requires a live mark.
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FPoseValueBundleCoWRef Local = Fixture.MakePelvisPitchAdditive(EUAFAdditiveSpace::Local);
	const FPoseValueBundleCoWRef Mesh = Fixture.MakePelvisPitchAdditive(EUAFAdditiveSpace::Mesh);
	const FPoseValueBundleCoWRef Root = Fixture.MakeRootSpaceAdditiveWithRootDelta();

	CHECK(Local.Get().GetValueSpace() == FValueSpace(EValueSpaceType::Local, true));
	CHECK(Mesh.Get().GetValueSpace() == FValueSpace(EMixedSpaceFlags::MeshRotation, true));
	CHECK(Root.Get().GetValueSpace() == FValueSpace(EMixedSpaceFlags::RootRotation, true));
}

TEST_CASE("FUAFMakeDynamicAdditiveAnimOp.RootSpaceDiscardsRootDelta", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FPoseValueBundleCoWRef Additive = Fixture.MakeRootSpaceAdditiveWithRootDelta();

	// The additive identity has a zero scale, an identity transform would double the scale of the root when applied.
	const FTransform AdditiveIdentity(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector);
	CHECK(AreTransformsEqual(GetBone(Additive.Get(), Fixture.RootIndex), AdditiveIdentity));

	// The children keep the delta relative to the root, which does not depend on the differing roots.
	CHECK(IsRotationEqual(Additive.Get(), Fixture.PelvisIndex, GetTestValues().Pitch20));
}

TEST_CASE("FUAFMakeDynamicAdditiveAnimOp.MeshSpaceKeepsRootDelta", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FAdditiveTestValues& Values = GetTestValues();
	const FPoseValueBundleCoWRef Additive = Fixture.MakeAdditive(EUAFAdditiveSpace::Mesh,
		Fixture.MakeBasePose(FTransform::Identity),
		Fixture.MakeLocalPose(FTransform(Values.Yaw30), Values.PelvisSourceLocal, Values.SpineLocal));

	CHECK(IsRotationEqual(Additive.Get(), Fixture.RootIndex, Values.Yaw30));
}

// Pins the local and mesh space results of the apply op against hand computed values.
// Routing every space through the shared apply code must not change existing content.
TEST_CASE("FUAFApplyAdditiveAnimOp.LocalAndMeshSpaceResultsUnchanged", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FAdditiveTestValues& Values = GetTestValues();
	const FQuat PelvisRotation = Values.PelvisLocal.GetRotation();

	FUAFApplyAdditiveAnimOp ApplyOp;

	{
		INFO("Local additive, the local delta is independent of the root");
		const FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
			FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(FTransform(Values.Yaw90))), Fixture.MakePelvisPitchAdditive(EUAFAdditiveSpace::Local));

		CHECK(Output.Get().GetValueSpace() == FValueSpace(EValueSpaceType::Local));
		CHECK(IsRotationEqual(Output.Get(), Fixture.RootIndex, Values.Yaw90));
		CHECK(IsRotationEqual(Output.Get(), Fixture.PelvisIndex, Values.Pitch20 * PelvisRotation));
	}

	{
		INFO("Mesh additive onto an unrotated root");
		const FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
			FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(FTransform::Identity)), Fixture.MakePelvisPitchAdditive(EUAFAdditiveSpace::Mesh));

		CHECK(Output.Get().GetValueSpace() == FValueSpace(EValueSpaceType::Local));
		CHECK(IsRotationEqual(Output.Get(), Fixture.PelvisIndex, Values.Pitch20 * PelvisRotation));
	}

	{
		INFO("Mesh additive onto a rotated root, the component space delta is expressed relative to the rotated root");
		const FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
			FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(FTransform(Values.Yaw90))), Fixture.MakePelvisPitchAdditive(EUAFAdditiveSpace::Mesh));

		CHECK(IsRotationEqual(Output.Get(), Fixture.RootIndex, Values.Yaw90));
		CHECK(IsRotationEqual(Output.Get(), Fixture.PelvisIndex, Values.Yaw90.Inverse() * Values.Pitch20 * Values.Yaw90 * PelvisRotation));
	}
}

TEST_CASE("FUAFApplyAdditiveAnimOp.RootSpaceKeepsBaseRoot", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FAdditiveTestValues& Values = GetTestValues();
	const FTransform BaseRoot(Values.Yaw90, FVector(0.0, 3.0, 0.0), FVector(1.5));

	FUAFApplyAdditiveAnimOp ApplyOp;
	const FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(BaseRoot)),
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeHandBuiltRootSpaceAdditive()));

	CHECK(Output.Get().GetValueSpace() == FValueSpace(EValueSpaceType::Local));
	CHECK(AreTransformsEqual(GetBone(Output.Get(), Fixture.RootIndex), BaseRoot));
	CHECK(IsRotationEqual(Output.Get(), Fixture.PelvisIndex, Values.Pitch20 * Values.PelvisLocal.GetRotation()));
}

// The expectation is computed independently of the apply code, half of a single axis rotation is the half angle rotation.
TEST_CASE("FUAFApplyAdditiveAnimOp.RootSpaceHalfWeight", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FAdditiveTestValues& Values = GetTestValues();
	const FTransform BaseRoot(Values.Yaw90 * Values.Pitch20);

	FUAFApplyAdditiveAnimOp ApplyOp;
	ApplyOp.SetAdditiveWeight(0.5f);
	const FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(BaseRoot)), Fixture.MakeRootSpaceAdditiveWithRootDelta());

	CHECK(AreTransformsEqual(GetBone(Output.Get(), Fixture.RootIndex), BaseRoot));
	CHECK(IsRotationEqual(Output.Get(), Fixture.PelvisIndex, Values.Pitch10 * Values.PelvisLocal.GetRotation()));
	CHECK(GetBone(Output.Get(), Fixture.PelvisIndex).GetTranslation().Equals(Values.PelvisLocal.GetTranslation(), AdditiveSpaceTolerance));
}

TEST_CASE("FUAFApplyAdditiveAnimOp.RootSpaceIndependentOfBaseRoot", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FAdditiveTestValues& Values = GetTestValues();
	const FPoseValueBundleCoWRef Additive = Fixture.MakeRootSpaceAdditiveWithRootDelta();

	FUAFApplyAdditiveAnimOp ApplyOp;
	ApplyOp.SetAdditiveWeight(0.75f);

	const FPoseValueBundleCoWRef Unrotated = Fixture.Run(ApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(FTransform::Identity)), FPoseValueBundleCoWRef(Additive));
	const FPoseValueBundleCoWRef Rotated = Fixture.Run(ApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(FTransform(Values.Yaw90 * Values.Pitch20))), FPoseValueBundleCoWRef(Additive));

	CHECK(AreTransformsEqual(GetBone(Unrotated.Get(), Fixture.PelvisIndex), GetBone(Rotated.Get(), Fixture.PelvisIndex)));
	CHECK(AreTransformsEqual(GetBone(Unrotated.Get(), Fixture.SpineIndex), GetBone(Rotated.Get(), Fixture.SpineIndex)));
}

// An empty base falls back to the reference pose, whose root is the one to keep.
TEST_CASE("FUAFApplyAdditiveAnimOp.RootSpaceEmptyBase", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FAdditiveTestValues& Values = GetTestValues();

	FScopedExpectedAnimationLog ExpectedLog(TEXT("The base input is empty"));

	FUAFApplyAdditiveAnimOp ApplyOp;
	const FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(FPoseValueBundleStack(Fixture.Evaluator->GetActiveNamedSet())),
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeHandBuiltRootSpaceAdditive()));

	CHECK(Output.Get().GetValueSpace() == FValueSpace(EValueSpaceType::Local));
	CHECK(AreTransformsEqual(GetBone(Output.Get(), Fixture.RootIndex), FTransform::Identity));
	CHECK(IsRotationEqual(Output.Get(), Fixture.PelvisIndex, Values.Pitch20 * Values.PelvisLocal.GetRotation()));
}

TEST_CASE("FUAFPerBoneApplyAdditiveAnimOp.RootSpaceMatchesApplyAdditive", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FPoseValueBundleCoWRef Additive = Fixture.MakeRootSpaceAdditiveWithRootDelta();
	const FTransform BaseRoot(GetTestValues().Yaw90);

	FUAFApplyAdditiveAnimOp ApplyOp;
	ApplyOp.SetAdditiveWeight(0.5f);
	const FPoseValueBundleCoWRef Expected = Fixture.Run(ApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(BaseRoot)), FPoseValueBundleCoWRef(Additive));

	FUAFPerBoneApplyAdditiveAnimOp PerBoneApplyOp;
	PerBoneApplyOp.SetUniformWeight(0.5f);
	const FPoseValueBundleCoWRef Output = Fixture.Run(PerBoneApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(BaseRoot)), FPoseValueBundleCoWRef(Additive));

	CHECK(Output.Get().GetValueSpace() == FValueSpace(EValueSpaceType::Local));
	CHECK(AreTransformsEqual(GetBone(Output.Get(), Fixture.RootIndex), GetBone(Expected.Get(), Fixture.RootIndex)));
	CHECK(AreTransformsEqual(GetBone(Output.Get(), Fixture.PelvisIndex), GetBone(Expected.Get(), Fixture.PelvisIndex)));
	CHECK(AreTransformsEqual(GetBone(Output.Get(), Fixture.SpineIndex), GetBone(Expected.Get(), Fixture.SpineIndex)));
}

// Per-bone weights reach the shared apply code as per-value weights, which must not interfere with the root restore.
TEST_CASE("FUAFPerBoneApplyAdditiveAnimOp.RootSpacePerBoneWeights", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FAdditiveTestValues& Values = GetTestValues();
	const FTransform BaseRoot(Values.Yaw90, FVector(0.0, 3.0, 0.0), FVector(1.5));

	FUAFPerBoneApplyAdditiveAnimOp UnweightedApplyOp;
	UnweightedApplyOp.SetUniformWeight(1.0f);
	const FPoseValueBundleCoWRef Unweighted = Fixture.Run(UnweightedApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(BaseRoot)), FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeHandBuiltRootSpaceAdditive()));

	{
		INFO("Full per-bone weights match the unweighted result");
		const TArray<float> FullWeights = { 1.0f, 1.0f, 1.0f };
		FUAFPerBoneApplyAdditiveAnimOp ApplyOp;
		ApplyOp.SetUniformWeight(1.0f);
		ApplyOp.SetSkeleton(Fixture.Skeleton.Get());
		ApplyOp.SetBoneWeights(FullWeights);
		const FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
			FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(BaseRoot)), FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeHandBuiltRootSpaceAdditive()));

		CHECK(AreTransformsEqual(GetBone(Output.Get(), Fixture.RootIndex), GetBone(Unweighted.Get(), Fixture.RootIndex)));
		CHECK(AreTransformsEqual(GetBone(Output.Get(), Fixture.PelvisIndex), GetBone(Unweighted.Get(), Fixture.PelvisIndex)));
		CHECK(AreTransformsEqual(GetBone(Output.Get(), Fixture.SpineIndex), GetBone(Unweighted.Get(), Fixture.SpineIndex)));
	}

	{
		INFO("Partial per-bone weights scale each bone and keep the base root");
		const TArray<float> PartialWeights = { 1.0f, 0.5f, 0.25f };
		FUAFPerBoneApplyAdditiveAnimOp ApplyOp;
		ApplyOp.SetUniformWeight(1.0f);
		ApplyOp.SetSkeleton(Fixture.Skeleton.Get());
		ApplyOp.SetBoneWeights(PartialWeights);
		const FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
			FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(BaseRoot)), FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeHandBuiltRootSpaceAdditive()));

		CHECK(AreTransformsEqual(GetBone(Output.Get(), Fixture.RootIndex), BaseRoot));
		CHECK(IsRotationEqual(Output.Get(), Fixture.PelvisIndex, Values.Pitch10 * Values.PelvisLocal.GetRotation()));
	}
}

TEST_CASE("FUAFPerBoneApplyAdditiveAnimOp.AdditiveBaseReturnsEmpty", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FScopedExpectedAnimationLog ExpectedLog(TEXT("The base input is additive"));

	FUAFPerBoneApplyAdditiveAnimOp PerBoneApplyOp;
	PerBoneApplyOp.SetUniformWeight(1.0f);
	const FPoseValueBundleCoWRef Output = Fixture.Run(PerBoneApplyOp, Fixture.MakePelvisPitchAdditive(EUAFAdditiveSpace::Mesh), Fixture.MakeRootSpaceAdditiveWithRootDelta());

	CHECK(Output.Get().IsEmpty());
}

// A base already in the space of the additive is applied as is and stays in that space.
TEST_CASE("FUAFApplyAdditiveAnimOp.MeshRotationBaseWithMeshSpaceAdditive", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FTransform BaseRoot(GetTestValues().Yaw90);
	const FPoseValueBundleCoWRef Additive = Fixture.MakePelvisPitchAdditive(EUAFAdditiveSpace::Mesh);

	FUAFApplyAdditiveAnimOp ApplyOp;
	const FPoseValueBundleCoWRef Expected = Fixture.Run(ApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(BaseRoot)), FPoseValueBundleCoWRef(Additive));

	FPoseValueBundleStack MeshRotationBase = Fixture.MakeBasePose(BaseRoot);
	Transformers::FBoneSpace::LocalToMeshRotation(MeshRotationBase, MeshRotationBase);
	FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(MoveTemp(MeshRotationBase)), FPoseValueBundleCoWRef(Additive));

	CHECK(Output.Get().GetValueSpace() == FValueSpace(EMixedSpaceFlags::MeshRotation));

	FPoseValueBundle& LocalOutput = Output.GetMutable();
	Transformers::FBoneSpace::MeshRotationToLocal(LocalOutput, LocalOutput);
	CHECK(AreTransformsEqual(GetBone(LocalOutput, Fixture.PelvisIndex), GetBone(Expected.Get(), Fixture.PelvisIndex)));
	CHECK(AreTransformsEqual(GetBone(LocalOutput, Fixture.SpineIndex), GetBone(Expected.Get(), Fixture.SpineIndex)));
}

// Only a base without a rotation space is converted, a base in any other rotation space than the additive is left untouched.
TEST_CASE("FUAFApplyAdditiveAnimOp.MismatchedNonLocalBaseSkipsAdditive", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FTransform BaseRoot(GetTestValues().Yaw90);

	FScopedExpectedAnimationLog ExpectedLog(TEXT("must be in local space or in the rotation space of the additive"));

	for (const EUAFAdditiveSpace Space : { EUAFAdditiveSpace::Local, EUAFAdditiveSpace::Root })
	{
		INFO("Space=" << static_cast<int32>(Space));

		const FPoseValueBundleCoWRef Additive = Space == EUAFAdditiveSpace::Root ? Fixture.MakeRootSpaceAdditiveWithRootDelta() : Fixture.MakePelvisPitchAdditive(Space);

		FPoseValueBundleStack MeshRotationBase = Fixture.MakeBasePose(BaseRoot);
		Transformers::FBoneSpace::LocalToMeshRotation(MeshRotationBase, MeshRotationBase);
		const FQuat BasePelvisRotation = GetBone(MeshRotationBase, Fixture.PelvisIndex).GetRotation();

		FUAFApplyAdditiveAnimOp ApplyOp;
		const FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
			FPoseValueBundleCoWRef::MakeFrom(MoveTemp(MeshRotationBase)), FPoseValueBundleCoWRef(Additive));

		CHECK(Output.Get().GetValueSpace() == FValueSpace(EMixedSpaceFlags::MeshRotation));
		CHECK(IsRotationEqual(Output.Get(), Fixture.PelvisIndex, BasePelvisRotation));
	}
}

// A base that holds values but has no space cannot convert, so the additive is skipped instead of converting it.
TEST_CASE("FUAFApplyAdditiveAnimOp.BaseWithoutSpaceSkipsAdditive", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FScopedExpectedAnimationLog ExpectedLog(TEXT("must be in local space or in the rotation space of the additive"));

	for (const EUAFAdditiveSpace Space : { EUAFAdditiveSpace::Mesh, EUAFAdditiveSpace::Root })
	{
		INFO("Space=" << static_cast<int32>(Space));

		const FPoseValueBundleCoWRef Additive = Space == EUAFAdditiveSpace::Root ? Fixture.MakeRootSpaceAdditiveWithRootDelta() : Fixture.MakePelvisPitchAdditive(Space);

		FPoseValueBundleStack BaseWithoutSpace = Fixture.MakeBasePose(FTransform::Identity);
		BaseWithoutSpace.SetValueSpace(FValueSpace());

		FUAFApplyAdditiveAnimOp ApplyOp;
		const FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
			FPoseValueBundleCoWRef::MakeFrom(MoveTemp(BaseWithoutSpace)), FPoseValueBundleCoWRef(Additive));

		CHECK(Output.Get().GetValueSpace() == FValueSpace());
		CHECK(IsRotationEqual(Output.Get(), Fixture.PelvisIndex, GetTestValues().PelvisLocal.GetRotation()));
	}
}

// Mesh and root additives convert their inputs from local space.
// An input in any other space gives the additive identity instead, including an input that holds values but has no space.
TEST_CASE("FUAFMakeDynamicAdditiveAnimOp.InputThatCannotConvertGivesIdentity", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FAdditiveTestValues& Values = GetTestValues();

	FScopedExpectedAnimationLog ExpectedLog(TEXT("input is in ["));

	const FValueSpace InvalidSpaces[] = { FValueSpace(), FValueSpace(EValueSpaceType::Component), FValueSpace(EMixedSpaceFlags::MeshRotation), FValueSpace(EMixedSpaceFlags::MeshScale) };

	for (const EUAFAdditiveSpace Space : { EUAFAdditiveSpace::Mesh, EUAFAdditiveSpace::Root })
	{
		const FValueSpace ExpectedSpace = Space == EUAFAdditiveSpace::Root ? FValueSpace(EMixedSpaceFlags::RootRotation, true) : FValueSpace(EMixedSpaceFlags::MeshRotation, true);

		for (const bool bInvalidInputIsBase : { true, false })
		{
			for (const FValueSpace& InvalidSpace : InvalidSpaces)
			{
				INFO("Space=" << static_cast<int32>(Space) << " InvalidInputIsBase=" << bInvalidInputIsBase << " InvalidSpace=" << TCHAR_TO_UTF8(*InvalidSpace.ToString()));

				FPoseValueBundleStack Base = Fixture.MakeBasePose(FTransform::Identity);
				FPoseValueBundleStack Source = Fixture.MakeLocalPose(FTransform::Identity, Values.PelvisSourceLocal, Values.SpineLocal);
				(bInvalidInputIsBase ? Base : Source).SetValueSpace(InvalidSpace);

				const FPoseValueBundleCoWRef Additive = Fixture.MakeAdditive(Space, MoveTemp(Base), MoveTemp(Source));

				CHECK(Additive.Get().GetValueSpace() == ExpectedSpace);
				CHECK(IsAdditiveIdentity(Additive.Get()));
			}
		}
	}
}

// A local additive keeps the space of its base, so the base must be in local, mesh rotation or root rotation space.
// A base in any other space gives the additive identity instead, including a base that holds values but has no space.
TEST_CASE("FUAFMakeDynamicAdditiveAnimOp.LocalSpaceBaseThatCannotMakeAdditiveGivesIdentity", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FAdditiveTestValues& Values = GetTestValues();

	FScopedExpectedAnimationLog ExpectedLog(TEXT("Base input is in ["));

	for (const FValueSpace& InvalidSpace : { FValueSpace(), FValueSpace(EValueSpaceType::Component), FValueSpace(EMixedSpaceFlags::MeshScale) })
	{
		INFO("InvalidSpace=" << TCHAR_TO_UTF8(*InvalidSpace.ToString()));

		FPoseValueBundleStack Base = Fixture.MakeBasePose(FTransform::Identity);
		Base.SetValueSpace(InvalidSpace);

		const FPoseValueBundleCoWRef Additive = Fixture.MakeAdditive(EUAFAdditiveSpace::Local,
			MoveTemp(Base), Fixture.MakeLocalPose(FTransform::Identity, Values.PelvisSourceLocal, Values.SpineLocal));

		CHECK(Additive.Get().GetValueSpace() == FValueSpace(EValueSpaceType::Local, true));
		CHECK(IsAdditiveIdentity(Additive.Get()));
	}
}

// A base already in root rotation space is applied as is and stays in that space, and its root is kept.
TEST_CASE("FUAFApplyAdditiveAnimOp.RootRotationBaseWithRootSpaceAdditive", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FTransform BaseRoot(GetTestValues().Yaw90, FVector(0.0, 3.0, 0.0), FVector(1.5));

	FUAFApplyAdditiveAnimOp ApplyOp;
	const FPoseValueBundleCoWRef Expected = Fixture.Run(ApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(BaseRoot)), FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeHandBuiltRootSpaceAdditive()));

	FPoseValueBundleStack RootRotationBase = Fixture.MakeBasePose(BaseRoot);
	Transformers::FBoneSpace::LocalToRootRotation(RootRotationBase, RootRotationBase);
	FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(MoveTemp(RootRotationBase)), FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeHandBuiltRootSpaceAdditive()));

	CHECK(Output.Get().GetValueSpace() == FValueSpace(EMixedSpaceFlags::RootRotation));

	FPoseValueBundle& LocalOutput = Output.GetMutable();
	Transformers::FBoneSpace::RootRotationToLocal(LocalOutput, LocalOutput);
	CHECK(AreTransformsEqual(GetBone(LocalOutput, Fixture.RootIndex), BaseRoot));
	CHECK(AreTransformsEqual(GetBone(LocalOutput, Fixture.PelvisIndex), GetBone(Expected.Get(), Fixture.PelvisIndex)));
	CHECK(AreTransformsEqual(GetBone(LocalOutput, Fixture.SpineIndex), GetBone(Expected.Get(), Fixture.SpineIndex)));
}

// Mesh scale does not affect how additives are applied, so a mesh scale base gets the same result as a local base and keeps its space.
TEST_CASE("FUAFApplyAdditiveAnimOp.MeshScaleBaseWithMeshSpaceAdditive", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FTransform BaseRoot(GetTestValues().Yaw90);
	const FPoseValueBundleCoWRef Additive = Fixture.MakePelvisPitchAdditive(EUAFAdditiveSpace::Mesh);

	FUAFApplyAdditiveAnimOp ApplyOp;
	const FPoseValueBundleCoWRef Expected = Fixture.Run(ApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(BaseRoot)), FPoseValueBundleCoWRef(Additive));

	for (const bool bBaseInMeshRotation : { false, true })
	{
		INFO("bBaseInMeshRotation=" << bBaseInMeshRotation);

		// Without mesh rotation the base is converted, with it the base is already in the rotation space of the additive.
		FPoseValueBundleStack MeshScaleBase = Fixture.MakeBasePose(BaseRoot);
		if (bBaseInMeshRotation)
		{
			Transformers::FBoneSpace::LocalToMeshRotation(MeshScaleBase, MeshScaleBase);
		}
		Transformers::FBoneSpace::LocalToMeshScale(MeshScaleBase, MeshScaleBase);
		const FValueSpace BaseSpace = MeshScaleBase.GetValueSpace();

		FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
			FPoseValueBundleCoWRef::MakeFrom(MoveTemp(MeshScaleBase)), FPoseValueBundleCoWRef(Additive));

		CHECK(Output.Get().GetValueSpace() == BaseSpace);

		FPoseValueBundle& LocalOutput = Output.GetMutable();
		Transformers::FBoneSpace::MeshScaleToLocal(LocalOutput, LocalOutput);
		if (bBaseInMeshRotation)
		{
			Transformers::FBoneSpace::MeshRotationToLocal(LocalOutput, LocalOutput);
		}
		CHECK(AreTransformsEqual(GetBone(LocalOutput, Fixture.PelvisIndex), GetBone(Expected.Get(), Fixture.PelvisIndex)));
		CHECK(AreTransformsEqual(GetBone(LocalOutput, Fixture.SpineIndex), GetBone(Expected.Get(), Fixture.SpineIndex)));
	}
}

// A mesh scale base has no rotation space, so a local additive cannot be applied to it.
TEST_CASE("FUAFApplyAdditiveAnimOp.MeshScaleBaseWithLocalAdditiveSkipsAdditive", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FScopedExpectedAnimationLog ExpectedLog(TEXT("must be in local space or in the rotation space of the additive"));

	FPoseValueBundleStack MeshScaleBase = Fixture.MakeBasePose(FTransform(GetTestValues().Yaw90));
	Transformers::FBoneSpace::LocalToMeshScale(MeshScaleBase, MeshScaleBase);
	const FValueSpace BaseSpace = MeshScaleBase.GetValueSpace();
	const FQuat BasePelvisRotation = GetBone(MeshScaleBase, Fixture.PelvisIndex).GetRotation();

	FUAFApplyAdditiveAnimOp ApplyOp;
	const FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(MoveTemp(MeshScaleBase)), Fixture.MakePelvisPitchAdditive(EUAFAdditiveSpace::Local));

	CHECK(Output.Get().GetValueSpace() == BaseSpace);
	CHECK(IsRotationEqual(Output.Get(), Fixture.PelvisIndex, BasePelvisRotation));
}

// A skeleton blend mask scales the additive per bone, a weight of M applies M times the additive delta.
TEST_CASE("FUAFApplyAdditiveAnimOp.BlendMaskScalesBoneWeights", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FAdditiveTestValues& Values = GetTestValues();

	// The root keeps the default mask value of 1.
	// The spine is set explicitly, otherwise it inherits the pelvis value.
	UE::UAF::Tests::PerValueBlend::FSkeletonBlendMaskTable Table(Fixture.Skeleton.Get());
	Table.SetValue(FName(TEXT("Pelvis")), 0.5f);
	Table.SetValue(FName(TEXT("Spine")), 0.0f);
	const TStrongObjectPtr<UUAFSkeletonBlendMask> BlendMask = Table.MakeBlendMask();

	// A translation only delta is applied as Base + Weight * Delta, so every expected value is exact.
	// The zero scale is the additive identity for scale.
	const FVector AdditiveTranslation(10.0, 20.0, 30.0);
	const FTransform AdditiveDelta(FQuat::Identity, AdditiveTranslation, FVector::ZeroVector);

	FPoseValueBundleStack Additive(Fixture.Evaluator->GetActiveNamedSet());
	Additive.InitPoseWithValueSpace(FValueSpace(EValueSpaceType::Local, true));
	TBoundValueMap<FBoneTransformAnimationAttribute>* AdditiveBoneTransforms = Additive.FindBoneTransforms();
	REQUIRE(AdditiveBoneTransforms != nullptr);
	AdditiveBoneTransforms->SetValue(Fixture.RootIndex, FBoneTransformAnimationAttribute{ AdditiveDelta });
	AdditiveBoneTransforms->SetValue(Fixture.PelvisIndex, FBoneTransformAnimationAttribute{ AdditiveDelta });
	AdditiveBoneTransforms->SetValue(Fixture.SpineIndex, FBoneTransformAnimationAttribute{ AdditiveDelta });

	FUAFApplyAdditiveAnimOp ApplyOp;
	ApplyOp.SetAdditiveWeight(1.0f);
	ApplyOp.SetBlendMask(BlendMask.Get());
	const FPoseValueBundleCoWRef Output = Fixture.Run(ApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(FTransform::Identity)), FPoseValueBundleCoWRef::MakeFrom(MoveTemp(Additive)));

	CHECK(Output.Get().GetValueSpace() == FValueSpace(EValueSpaceType::Local));

	{
		INFO("Mask weight 1 applies the full delta");
		CHECK(AreTransformsEqual(GetBone(Output.Get(), Fixture.RootIndex), FTransform(FQuat::Identity, AdditiveTranslation)));
	}

	{
		INFO("Mask weight 0.5 applies half of the delta");
		const FTransform ExpectedPelvis(Values.PelvisLocal.GetRotation(), Values.PelvisLocal.GetTranslation() + 0.5 * AdditiveTranslation);
		CHECK(AreTransformsEqual(GetBone(Output.Get(), Fixture.PelvisIndex), ExpectedPelvis));
	}

	{
		INFO("Mask weight 0 keeps the base");
		CHECK(AreTransformsEqual(GetBone(Output.Get(), Fixture.SpineIndex), Values.SpineLocal));
	}
}

// The make and cache node used by layers creates its cached additive in the authored space.
TEST_CASE("FUAFMakeAndCacheAdditivePoseNode.RootSpaceCachesRootSpaceAdditive", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	const FAdditiveTestValues& Values = GetTestValues();
	const FName BaseCacheName("LeanBase");
	const FName AdditiveCacheName("LeanAdditive");

	Fixture.Evaluator->GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(Fixture.MakeBasePose(FTransform::Identity)));
	FUAFPopAndCachePoseAnimOp CacheOp;
	CacheOp.SetCachedPoseKey(FUAFCachedPoseKey::FromName(BaseCacheName));
	CacheOp.EvaluateValues(*Fixture.Evaluator);

	FUAFMakeAndCacheAdditivePoseNodeDesc Desc;
	Desc.AdditiveCachedPoseName = FBindableName(AdditiveCacheName);
	Desc.CachedPoseName = FBindableName(BaseCacheName);
	Desc.CachedPoseMakeAdditiveRole = EUAFMakeDynamicAdditivePoseRole::Base;
	Desc.AdditiveSpace = EUAFAdditiveSpace::Root;

	UObject* HostObject = nullptr;
	FUAFAssetInstance* VariablesOwner = nullptr;
	FUAFAnimNodeReferenceCollector GCReferences;
	{
		FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.0f);
		FUAFAnimNodePtr Node = Desc.CreateInstance(Context);
		REQUIRE(Node.GetReference() != nullptr);
		REQUIRE(Node->GetPostAnimOp() != nullptr);

		// The source root differs from the cached base root, which root space has to discard.
		Fixture.Evaluator->GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(
			Fixture.MakeLocalPose(FTransform(Values.Yaw30, FVector(20.0, 0.0, 0.0), FVector(2.0)), Values.PelvisSourceLocal, Values.SpineLocal)));
		Node->GetPostAnimOp()->EvaluateValues(*Fixture.Evaluator);
		CHECK(Fixture.Evaluator->GetEvaluationStack().Num() == 0);
	}

	const FPoseValueBundleCoWRef* CachedAdditive = Fixture.Evaluator->FindCachedPose(FUAFCachedPoseKey::FromName(AdditiveCacheName));
	REQUIRE(CachedAdditive != nullptr);
	CHECK(CachedAdditive->Get().GetValueSpace() == FValueSpace(EMixedSpaceFlags::RootRotation, true));
	CHECK(AreTransformsEqual(GetBone(CachedAdditive->Get(), Fixture.RootIndex), FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector)));
	CHECK(IsRotationEqual(CachedAdditive->Get(), Fixture.PelvisIndex, Values.Pitch20));
}

TEST_CASE("UAFAdditiveSpaceAnimOps.MismatchedAdditiveSpacesReturnEmpty", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	FEvaluatorFixture Fixture;
	REQUIRE(Fixture.Setup());

	FScopedExpectedAnimationLog ExpectedLog(TEXT("Inputs do not share the same space"));

	{
		INFO("BlendTwo");

		FUAFBlendTwoAnimOp BlendOp;
		BlendOp.SetInterpolationAlpha(0.5f);
		BlendOp.SetBlendOption(EAlphaBlendOption::Linear);
		const FPoseValueBundleCoWRef Output = Fixture.Run(BlendOp, Fixture.MakePelvisPitchAdditive(EUAFAdditiveSpace::Mesh), Fixture.MakeRootSpaceAdditiveWithRootDelta());

		CHECK(Output.Get().IsEmpty());
	}

	{
		INFO("PerBoneBlend");

		FUAFPerBoneBlendAnimOp BlendOp;
		BlendOp.SetUniformWeight(0.5f);
		const FPoseValueBundleCoWRef Output = Fixture.Run(BlendOp, Fixture.MakePelvisPitchAdditive(EUAFAdditiveSpace::Mesh), Fixture.MakeRootSpaceAdditiveWithRootDelta());

		CHECK(Output.Get().IsEmpty());
	}

	{
		INFO("BlendAccumulate");

		FUAFBlendAccumulateAnimOp BlendOp;
		BlendOp.SetScaleFactor(0.5f);
		const FPoseValueBundleCoWRef Output = Fixture.Run(BlendOp, Fixture.MakePelvisPitchAdditive(EUAFAdditiveSpace::Mesh), Fixture.MakeRootSpaceAdditiveWithRootDelta());

		CHECK(Output.Get().IsEmpty());
	}
}

// Montages pass bone weights that already include the montage weight, so the uniform weight only applies to values without a bone weight.
TEST_CASE("FUAFPerBoneBlendAnimOp.BoneWeightsAreNotScaledByTheUniformWeight", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	PerValueBlend::FPerValueEvaluatorFixture Fixture;

	const float BoneWeights[] = { 0.75f, 0.25f, 0.25f, 0.0f };
	FUAFPerBoneBlendAnimOp BlendOp;
	BlendOp.SetSkeleton(Fixture.Skeleton.Get());
	BlendOp.SetUniformWeight(0.5f);
	BlendOp.SetBoneWeights(BoneWeights);
	const FPoseValueBundleCoWRef OutputRef = Fixture.Blend(BlendOp,
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakePose(0.0f)), FPoseValueBundleCoWRef::MakeFrom(Fixture.MakePose(1.0f)));
	const FPoseValueBundle& Output = OutputRef.Get();

	CHECK(PerValueBlend::GetBoneWeightB(Output, PerValueBlend::RootBoneName) == PerValueBlend::ApproxWeight(0.75));
	CHECK(PerValueBlend::GetBoneWeightB(Output, PerValueBlend::PelvisBoneName) == PerValueBlend::ApproxWeight(0.25));
	CHECK(PerValueBlend::GetBoneWeightB(Output, PerValueBlend::SpineBoneName) == PerValueBlend::ApproxWeight(0.25));
	CHECK(PerValueBlend::GetBoneWeightB(Output, PerValueBlend::HeadBoneName) == PerValueBlend::ApproxWeight(0.0));
	CHECK(PerValueBlend::GetCurveWeightB(Output, PerValueBlend::CurveWithoutEntryName) == PerValueBlend::ApproxWeight(0.5));
	CHECK(PerValueBlend::GetUnboundVectorWeightB(Output, PerValueBlend::UnboundVectorName) == PerValueBlend::ApproxWeight(0.5));
}

// Montages pass bone weights that already include the montage weight, so the uniform weight only applies to values without a bone weight.
TEST_CASE("FUAFPerBoneApplyAdditiveAnimOp.BoneWeightsAreNotScaledByTheUniformWeight", "[UAF][UAFAnimNode][unit][MustPass]")
{
	FMemMark MemMark(FMemStack::Get());
	PerValueBlend::FPerValueEvaluatorFixture Fixture;

	const float BoneWeights[] = { 0.75f, 0.25f, 0.25f, 0.0f };
	FUAFPerBoneApplyAdditiveAnimOp ApplyOp;
	ApplyOp.SetSkeleton(Fixture.Skeleton.Get());
	ApplyOp.SetUniformWeight(0.5f);
	ApplyOp.SetBoneWeights(BoneWeights);
	const FPoseValueBundleCoWRef OutputRef = Fixture.Blend(ApplyOp,
		FPoseValueBundleCoWRef::MakeFrom(Fixture.MakePose(0.0f)), FPoseValueBundleCoWRef::MakeFrom(MakePerValueAdditive(Fixture, 1.0f)));
	const FPoseValueBundle& Output = OutputRef.Get();

	CHECK(PerValueBlend::GetBoneWeightB(Output, PerValueBlend::RootBoneName) == PerValueBlend::ApproxWeight(0.75));
	CHECK(PerValueBlend::GetBoneWeightB(Output, PerValueBlend::PelvisBoneName) == PerValueBlend::ApproxWeight(0.25));
	CHECK(PerValueBlend::GetBoneWeightB(Output, PerValueBlend::SpineBoneName) == PerValueBlend::ApproxWeight(0.25));
	CHECK(PerValueBlend::GetBoneWeightB(Output, PerValueBlend::HeadBoneName) == PerValueBlend::ApproxWeight(0.0));
	CHECK(PerValueBlend::GetCurveWeightB(Output, PerValueBlend::CurveWithoutEntryName) == PerValueBlend::ApproxWeight(0.5));
	CHECK(PerValueBlend::GetUnboundVectorWeightB(Output, PerValueBlend::UnboundVectorName) == PerValueBlend::ApproxWeight(0.5));
}
