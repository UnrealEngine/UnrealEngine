// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "Animation/BuiltInAttributeTypes.h"
#include "TransformerTestUtil.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/Attributes/UAFAttributeSchema.h"
#include "UAF/ValueRuntime/ValueRuntimeRegistry.h"
#include "UAF/ValueRuntime/Transformers/Accumulate.h"
#include "UAF/ValueRuntime/Transformers/AdditiveSpace.h"
#include "UAF/ValueRuntime/Transformers/Interpolate.h"
#include "UAF/ValueRuntime/Transformers/Layer.h"
#include "UAF/ValueRuntime/Transformers/Overwrite.h"
#include "UAF/ValueRuntime/WeightValueBundle.h"
#include "UObject/Package.h"

#include <catch2/catch_test_macros.hpp>

// Tests the per-value weight overloads of the value transformers.
// Every test gives the per-value weights and the default weight different values, so a weight lookup miss changes the output.
namespace UE::UAF::PerValueWeightTransformerTests
{
	constexpr const TCHAR* CurveName = TEXT("CurveA");
	constexpr const TCHAR* BoneName = TEXT("BoneA");

	constexpr float CurveValueA = 5.0f;
	constexpr float CurveValueB = 8.0f;
	constexpr float CurveTolerance = 1.0e-4f;

	// The weight that the weight bundle holds for every value that it has a weight map for.
	constexpr float PerValueWeight = 0.5f;

	// The default weight when every bound map has a weight map, so a lookup miss gives a different result.
	constexpr float ZeroDefaultWeight = 0.0f;

	// The default weight when the float curve map has no weight map, so it differs from both 0.0 and PerValueWeight.
	constexpr float MissingWeightMapDefaultWeight = 0.25f;

	// The same values as BoneTransformAttributeTransformerTests.cpp, so the expected bone results use the same proven formulas.
	FTransform MakeBoneValueA()
	{
		return FTransform(FQuat::Identity, FVector(100.0, 200.0, 300.0), FVector(31.04, 123.3, 0.133));
	}

	FTransform MakeBoneValueB()
	{
		return FTransform(FQuat(0.0, 1.0, 0.0, 0.0), FVector(400.0, 500.0, 600.0), FVector(2.31, 12.14, 0.145));
	}

	// The Float32 formats compute in single precision and the expectations compute in double precision.
	float BoneToleranceFor(EBoneTransformType TransformType)
	{
		return TransformType == EBoneTransformType::VQSf || TransformType == EBoneTransformType::VQVf ? 1.0e-3f : 1.0e-4f;
	}

	// Builds a set binding where SetA holds one float curve and one bone.
	// Both bound maps are in one bundle, so each transformer must look up the weight map of each attribute type.
	TStrongObjectPtr<UAbstractSkeletonSetBinding> BuildCurveAndBoneSetBinding()
	{
		TValueOrError<TStrongObjectPtr<UAbstractSkeletonSetBinding>, FString> SetBindingResult = Tests::BuildSetBinding([](TNonNullPtr<USkeleton> Skeleton)
			{
				// Cast away the const to add our bone to the skeleton.
				FReferenceSkeleton& RefSkeleton = const_cast<FReferenceSkeleton&>(Skeleton->GetReferenceSkeleton());
				FReferenceSkeletonModifier SkeletonModifier(RefSkeleton, Skeleton);
				SkeletonModifier.Add(FMeshBoneInfo(BoneName, BoneName, INDEX_NONE), FTransform::Identity);

				// The modifier rebuilds the skeleton when it goes out of scope here.
			});

		REQUIRE_MESSAGE((SetBindingResult.HasError() ? *SetBindingResult.GetError() : *FString()), !SetBindingResult.HasError());

		TStrongObjectPtr<UAbstractSkeletonSetBinding> SetBinding = SetBindingResult.GetValue();
		const UAbstractSkeletonSetCollection* SetCollection = SetBinding->GetSetCollection();
		const FUAFSetGuid SetAGuid = SetCollection->FindSetGuid(TEXT("SetA"));

		SetBinding->AddAttributeToSet(CurveName, FFloatAnimationAttribute::StaticStruct(), SetAGuid);
		SetBinding->AddBoneToSet(BoneName, SetAGuid);

		return SetBinding;
	}

	// Sets the value space of Bundle and writes one bound curve value and one bound bone transform into it.
	void InitInputBundle(FValueBundle& Bundle, EBoneTransformType TransformType, bool bIsAdditive, float CurveValue, const FTransform& BoneValue)
	{
		Bundle.SetValueSpace(FValueSpace(EValueSpaceType::Local, bIsAdditive));

		const FNamedSetSchema& NamedSet = Bundle.GetNamedSet();

		const FTypedSetSchema* CurveTypedSet = NamedSet.FindTypedSet<FFloatAnimationAttribute>();
		REQUIRE(CurveTypedSet != nullptr);
		const FAttributeSetIndex CurveIndex = CurveTypedSet->FindIndex(CurveName);
		REQUIRE(CurveIndex.IsValid());

		TBoundValueMap<FFloatAnimationAttribute>* Curves = Bundle.GetBoundValueMaps().FindOrAdd<FFloatAnimationAttribute>(FAttributeMappingKey::MakeFromTo<FFloatAnimationAttribute>());
		REQUIRE(Curves != nullptr);
		Curves->FillWithIdentity(false);
		Curves->SetValue(CurveIndex, FFloatAnimationAttribute{ CurveValue });

		const FTypedSetSchema* BoneTypedSet = NamedSet.FindTypedSet<FBoneTransformAnimationAttribute>();
		REQUIRE(BoneTypedSet != nullptr);
		const FAttributeSetIndex BoneIndex = BoneTypedSet->FindIndex(BoneName);
		REQUIRE(BoneIndex.IsValid());

		TBoundValueMap<FBoneTransformAnimationAttribute>* Bones = Tests::MakeBoneTransformMapFactory(TransformType)(Bundle.GetBoundValueMaps(), FAttributeMappingKey::MakeFromTo<FBoneTransformAnimationAttribute>());
		REQUIRE(Bones != nullptr);
		Bones->FillWithIdentity(false);
		Bones->SetValue(BoneIndex, FBoneTransformAnimationAttribute{ BoneValue });
	}

	// Checks the bound curve and the bound bone of Output.
	// The unbound values are not checked, because they always use the default weight.
	void CheckBoundOutput(const FValueBundle& Output, EBoneTransformType TransformType, float ExpectedCurve, const FTransform& ExpectedBone)
	{
		const FNamedSetSchema& NamedSet = Output.GetNamedSet();

		const TBoundValueMap<FFloatAnimationAttribute>* Curves = Output.GetBoundValueMaps().Find<FFloatAnimationAttribute>(FAttributeMappingKey::MakeFromTo<FFloatAnimationAttribute>());
		REQUIRE(Curves != nullptr);
		const TOptional<FString> CurveLayoutError = Tests::ValidateBoundMapLayout<FFloatAnimationAttribute>(*Curves);
		CHECK_MESSAGE((CurveLayoutError.IsSet() ? *CurveLayoutError : FString()), !CurveLayoutError.IsSet());

		const float CurveResult = Curves->GetValue(NamedSet.FindTypedSet<FFloatAnimationAttribute>()->FindIndex(CurveName)).Value;
		CHECK_MESSAGE(FString::Printf(TEXT("Curve: expected %f, received %f"), ExpectedCurve, CurveResult), FMath::IsNearlyEqual(CurveResult, ExpectedCurve, CurveTolerance));

		const TBoundValueMap<FBoneTransformAnimationAttribute>* Bones = Output.GetBoundValueMaps().Find<FBoneTransformAnimationAttribute>(FAttributeMappingKey::MakeFromTo<FBoneTransformAnimationAttribute>());
		REQUIRE(Bones != nullptr);
		const TOptional<FString> BoneLayoutError = Tests::ValidateBoundMapLayout<FBoneTransformAnimationAttribute>(*Bones);
		CHECK_MESSAGE((BoneLayoutError.IsSet() ? *BoneLayoutError : FString()), !BoneLayoutError.IsSet());

		const FTransform BoneResult = Bones->GetValue(NamedSet.FindTypedSet<FBoneTransformAnimationAttribute>()->FindIndex(BoneName)).Value;
		CHECK_MESSAGE(FString::Printf(TEXT("Bone: expected %s, received %s"), *ExpectedBone.ToHumanReadableString(), *BoneResult.ToHumanReadableString()), ExpectedBone.Equals(BoneResult, BoneToleranceFor(TransformType)));
	}

	using FUnaryTransformFunction = TFunctionRef<void(const FValueBundle& Input, FValueBundle& Output)>;
	using FBinaryTransformFunction = TFunctionRef<void(const FValueBundle& InputA, const FValueBundle& InputB, FValueBundle& Output)>;
	using FCheckOutputFunction = TFunctionRef<void(const FValueBundle& Output)>;

	// Runs Transform with a separate output and in place, because the transformers look up the weights in both branches.
	void RunUnaryTransformForEachOutput(const FValueBundleHeap& Input, FUnaryTransformFunction Transform, FCheckOutputFunction CheckOutput)
	{
		{
			INFO("Output=Separate");
			FValueBundleHeap Output(Input.GetNamedSet());
			Transform(Input, Output);
			CheckOutput(Output);
		}

		{
			INFO("Output=InPlace");
			FValueBundleHeap InputCopy(Input.GetNamedSet());
			InputCopy = Input;
			Transform(InputCopy, InputCopy);
			CheckOutput(InputCopy);
		}
	}

	// Runs Transform with a separate output, in place into InputA, and in place into InputB.
	// The transformers look up the weights in the separate output branch and in the in-place branch.
	void RunBinaryTransformForEachOutput(const FValueBundleHeap& InputA, const FValueBundleHeap& InputB, FBinaryTransformFunction Transform, FCheckOutputFunction CheckOutput)
	{
		{
			INFO("Output=Separate");
			FValueBundleHeap Output(InputA.GetNamedSet());
			Transform(InputA, InputB, Output);
			CheckOutput(Output);
		}

		{
			INFO("Output=InPlaceA");
			FValueBundleHeap InputACopy(InputA.GetNamedSet());
			InputACopy = InputA;
			Transform(InputACopy, InputB, InputACopy);
			CheckOutput(InputACopy);
		}

		{
			INFO("Output=InPlaceB");
			FValueBundleHeap InputBCopy(InputB.GetNamedSet());
			InputBCopy = InputB;
			Transform(InputA, InputBCopy, InputBCopy);
			CheckOutput(InputBCopy);
		}
	}

	// Output = A + (B * WeightB), see FAccumulate_FloatAttribute::TransformBoundValueMap.
	void CheckAccumulate(const FNamedSetSchema& NamedSet, EBoneTransformType TransformType, const FWeightValueBundle& PerValueWeights, float DefaultWeight, float ExpectedCurveWeight, float ExpectedBoneWeight)
	{
		INFO("Accumulate");

		FValueBundleHeap InputA(NamedSet);
		InitInputBundle(InputA, TransformType, false, CurveValueA, Tests::SanitizeForFormat(TransformType, MakeBoneValueA()));
		FValueBundleHeap InputB(NamedSet);
		InitInputBundle(InputB, TransformType, false, CurveValueB, Tests::SanitizeForFormat(TransformType, MakeBoneValueB()));

		const float ExpectedCurve = CurveValueA + (CurveValueB * ExpectedCurveWeight);
		const FTransform ComputedBone = Tests::SanitizeForFormat(TransformType, MakeBoneValueA()) + (Tests::SanitizeForFormat(TransformType, MakeBoneValueB()) * ScalarRegister(ExpectedBoneWeight));
		const FTransform ExpectedBone = Tests::SanitizeForFormat(TransformType, ComputedBone);

		RunBinaryTransformForEachOutput(InputA, InputB,
			[&PerValueWeights, DefaultWeight](const FValueBundle& TransformInputA, const FValueBundle& TransformInputB, FValueBundle& Output)
			{
				const auto& TransformerMap = FValueRuntimeRegistry::Get().GetTransformerMap();
				Transformers::FAccumulate::Apply(TransformerMap, TransformInputA, TransformInputB, PerValueWeights, DefaultWeight, Output);
			},
			[TransformType, ExpectedCurve, &ExpectedBone](const FValueBundle& Output)
			{
				CheckBoundOutput(Output, TransformType, ExpectedCurve, ExpectedBone);
			});
	}

	// Output = Lerp(A, B, PerValueWeight * ScaleFactor) for a value with a weight map, and Lerp(A, B, WeightB) for a value with none.
	// See FInterpolate_FloatAttribute::TransformBoundValueMap.
	void CheckInterpolate(const FNamedSetSchema& NamedSet, EBoneTransformType TransformType, const FWeightValueBundle& PerValueWeights, float WeightB, float PerValueWeightsScaleFactor, float ExpectedCurveWeight, float ExpectedBoneWeight)
	{
		INFO("Interpolate");

		FValueBundleHeap InputA(NamedSet);
		InitInputBundle(InputA, TransformType, false, CurveValueA, Tests::SanitizeForFormat(TransformType, MakeBoneValueA()));
		FValueBundleHeap InputB(NamedSet);
		InitInputBundle(InputB, TransformType, false, CurveValueB, Tests::SanitizeForFormat(TransformType, MakeBoneValueB()));

		const float ExpectedCurve = FMath::Lerp(CurveValueA, CurveValueB, ExpectedCurveWeight);
		FTransform ComputedBone = Tests::SanitizeForFormat(TransformType, MakeBoneValueA());
		ComputedBone.BlendWith(Tests::SanitizeForFormat(TransformType, MakeBoneValueB()), ExpectedBoneWeight);
		const FTransform ExpectedBone = Tests::SanitizeForFormat(TransformType, ComputedBone);

		RunBinaryTransformForEachOutput(InputA, InputB,
			[&PerValueWeights, WeightB, PerValueWeightsScaleFactor](const FValueBundle& TransformInputA, const FValueBundle& TransformInputB, FValueBundle& Output)
			{
				const auto& TransformerMap = FValueRuntimeRegistry::Get().GetTransformerMap();
				Transformers::FInterpolate::Apply(TransformerMap, TransformInputA, TransformInputB, PerValueWeights, WeightB, PerValueWeightsScaleFactor, Output);
			},
			[TransformType, ExpectedCurve, &ExpectedBone](const FValueBundle& Output)
			{
				CheckBoundOutput(Output, TransformType, ExpectedCurve, ExpectedBone);
			});
	}

	// Output = Lerp(Base, Layer, LayerWeight), see FLayer_FloatAttribute::TransformBoundValueMap.
	void CheckLayer(const FNamedSetSchema& NamedSet, EBoneTransformType TransformType, const FWeightValueBundle& PerValueWeights, float DefaultWeight, float ExpectedCurveWeight, float ExpectedBoneWeight)
	{
		INFO("Layer");

		// The base and the layer use the same named set, so the layer can also be the output.
		FValueBundleHeap Base(NamedSet);
		InitInputBundle(Base, TransformType, false, CurveValueA, Tests::SanitizeForFormat(TransformType, MakeBoneValueA()));
		FValueBundleHeap Layer(NamedSet);
		InitInputBundle(Layer, TransformType, false, CurveValueB, Tests::SanitizeForFormat(TransformType, MakeBoneValueB()));

		const float ExpectedCurve = FMath::Lerp(CurveValueA, CurveValueB, ExpectedCurveWeight);
		FTransform ComputedBone = Tests::SanitizeForFormat(TransformType, MakeBoneValueA());
		ComputedBone.BlendWith(Tests::SanitizeForFormat(TransformType, MakeBoneValueB()), ExpectedBoneWeight);
		const FTransform ExpectedBone = Tests::SanitizeForFormat(TransformType, ComputedBone);

		RunBinaryTransformForEachOutput(Base, Layer,
			[&PerValueWeights, DefaultWeight](const FValueBundle& TransformBase, const FValueBundle& TransformLayer, FValueBundle& Output)
			{
				const auto& TransformerMap = FValueRuntimeRegistry::Get().GetTransformerMap();
				Transformers::FLayer::Apply(TransformerMap, TransformBase, TransformLayer, PerValueWeights, DefaultWeight, Output);
			},
			[TransformType, ExpectedCurve, &ExpectedBone](const FValueBundle& Output)
			{
				CheckBoundOutput(Output, TransformType, ExpectedCurve, ExpectedBone);
			});
	}

	// Output = Input * Weight, see FOverwrite_FloatAttribute::TransformBoundValueMap.
	void CheckOverwrite(const FNamedSetSchema& NamedSet, EBoneTransformType TransformType, const FWeightValueBundle& PerValueWeights, float DefaultWeight, float ExpectedCurveWeight, float ExpectedBoneWeight)
	{
		INFO("Overwrite");

		FValueBundleHeap Input(NamedSet);
		InitInputBundle(Input, TransformType, false, CurveValueA, Tests::SanitizeForFormat(TransformType, MakeBoneValueA()));

		const float ExpectedCurve = CurveValueA * ExpectedCurveWeight;
		const FTransform ComputedBone = Tests::SanitizeForFormat(TransformType, MakeBoneValueA()) * ScalarRegister(ExpectedBoneWeight);
		const FTransform ExpectedBone = Tests::SanitizeForFormat(TransformType, ComputedBone);

		RunUnaryTransformForEachOutput(Input,
			[&PerValueWeights, DefaultWeight](const FValueBundle& TransformInput, FValueBundle& Output)
			{
				const auto& TransformerMap = FValueRuntimeRegistry::Get().GetTransformerMap();
				Transformers::FOverwrite::Apply(TransformerMap, TransformInput, PerValueWeights, DefaultWeight, Output);
			},
			[TransformType, ExpectedCurve, &ExpectedBone](const FValueBundle& Output)
			{
				CheckBoundOutput(Output, TransformType, ExpectedCurve, ExpectedBone);
			});
	}

	// Output = Base + (Weight * Additive), see FApplyAdditiveSpace_FloatAttribute::TransformBoundValueMap.
	void CheckApplyAdditiveSpace(const FNamedSetSchema& NamedSet, EBoneTransformType TransformType, const FWeightValueBundle& PerValueWeights, float DefaultWeight, float ExpectedCurveWeight, float ExpectedBoneWeight)
	{
		INFO("ApplyAdditiveSpace");

		FValueBundleHeap Base(NamedSet);
		InitInputBundle(Base, TransformType, false, CurveValueA, Tests::SanitizeForFormat(TransformType, MakeBoneValueA()));
		FValueBundleHeap Additive(NamedSet);
		InitInputBundle(Additive, TransformType, true, CurveValueB, Tests::SanitizeForFormat(TransformType, MakeBoneValueB()));

		const float ExpectedCurve = CurveValueA + (ExpectedCurveWeight * CurveValueB);
		FTransformAnimationAttribute ComputedBone(Tests::SanitizeForFormat(TransformType, MakeBoneValueA()));
		ComputedBone.Accumulate(FTransformAnimationAttribute(Tests::SanitizeForFormat(TransformType, MakeBoneValueB())), ExpectedBoneWeight, EAdditiveAnimationType::AAT_LocalSpaceBase);
		const FTransform ExpectedBone = Tests::SanitizeForFormat(TransformType, ComputedBone.Value);

		RunBinaryTransformForEachOutput(Base, Additive,
			[&PerValueWeights, DefaultWeight](const FValueBundle& TransformBase, const FValueBundle& TransformAdditive, FValueBundle& Output)
			{
				const auto& TransformerMap = FValueRuntimeRegistry::Get().GetTransformerMap();
				Transformers::FApplyAdditiveSpace::Apply(TransformerMap, TransformBase, TransformAdditive, PerValueWeights, DefaultWeight, Output);
			},
			[TransformType, ExpectedCurve, &ExpectedBone](const FValueBundle& Output)
			{
				CheckBoundOutput(Output, TransformType, ExpectedCurve, ExpectedBone);
			});
	}
}

TEST_CASE("UAF.ValueRuntime.Transformers.ApplyAdditiveSpace.PerValueWeightsOverrideDefaultWeight", "[UAF][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::PerValueWeightTransformerTests;

	ON_SCOPE_EXIT{ CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); };

	TStrongObjectPtr<UAbstractSkeletonSetBinding> SetBinding = BuildCurveAndBoneSetBinding();
	const UUAFAttributeSchema* Schema = SetBinding->GetOrAddAttributeSchema(nullptr);
	REQUIRE(Schema != nullptr);
	const FNamedSetSchema* NamedSet = Schema->FindNamedSet("SetA");
	REQUIRE(NamedSet != nullptr);

	FWeightValueBundleHeap PerValueWeights(*NamedSet);
	REQUIRE(PerValueWeights.FillWeights<FFloatAnimationAttribute>(PerValueWeight) != nullptr);
	REQUIRE(PerValueWeights.FillWeights<FBoneTransformAnimationAttribute>(PerValueWeight) != nullptr);

	// The default weight of 0.0 returns the base, so only a per-value weight lookup gives the expected result.
	for (EBoneTransformType TransformType : UE::UAF::Tests::AllBoneTransformTypes())
	{
		INFO("TransformType=" << static_cast<int32>(TransformType));
		CheckApplyAdditiveSpace(*NamedSet, TransformType, PerValueWeights, ZeroDefaultWeight, PerValueWeight, PerValueWeight);
	}
}

TEST_CASE("UAF.ValueRuntime.Transformers.PerValueWeights.AccumulateLayerOverwrite", "[UAF][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::PerValueWeightTransformerTests;

	ON_SCOPE_EXIT{ CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); };

	TStrongObjectPtr<UAbstractSkeletonSetBinding> SetBinding = BuildCurveAndBoneSetBinding();
	const UUAFAttributeSchema* Schema = SetBinding->GetOrAddAttributeSchema(nullptr);
	REQUIRE(Schema != nullptr);
	const FNamedSetSchema* NamedSet = Schema->FindNamedSet("SetA");
	REQUIRE(NamedSet != nullptr);

	FWeightValueBundleHeap PerValueWeights(*NamedSet);
	REQUIRE(PerValueWeights.FillWeights<FFloatAnimationAttribute>(PerValueWeight) != nullptr);
	REQUIRE(PerValueWeights.FillWeights<FBoneTransformAnimationAttribute>(PerValueWeight) != nullptr);

	// The default weight of 0.0 gives a different result for each transformer, so a weight lookup miss fails the test.
	for (EBoneTransformType TransformType : UE::UAF::Tests::AllBoneTransformTypes())
	{
		INFO("TransformType=" << static_cast<int32>(TransformType));
		CheckAccumulate(*NamedSet, TransformType, PerValueWeights, ZeroDefaultWeight, PerValueWeight, PerValueWeight);
		CheckLayer(*NamedSet, TransformType, PerValueWeights, ZeroDefaultWeight, PerValueWeight, PerValueWeight);
		CheckOverwrite(*NamedSet, TransformType, PerValueWeights, ZeroDefaultWeight, PerValueWeight, PerValueWeight);
	}
}

TEST_CASE("UAF.ValueRuntime.Transformers.PerValueWeights.Interpolate", "[UAF][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::PerValueWeightTransformerTests;

	ON_SCOPE_EXIT{ CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); };

	TStrongObjectPtr<UAbstractSkeletonSetBinding> SetBinding = BuildCurveAndBoneSetBinding();
	const UUAFAttributeSchema* Schema = SetBinding->GetOrAddAttributeSchema(nullptr);
	REQUIRE(Schema != nullptr);
	const FNamedSetSchema* NamedSet = Schema->FindNamedSet("SetA");
	REQUIRE(NamedSet != nullptr);

	FWeightValueBundleHeap PerValueWeights(*NamedSet);
	REQUIRE(PerValueWeights.FillWeights<FFloatAnimationAttribute>(PerValueWeight) != nullptr);
	REQUIRE(PerValueWeights.FillWeights<FBoneTransformAnimationAttribute>(PerValueWeight) != nullptr);

	// The scale factor applies only to the per-value weights.
	// WeightB, PerValueWeight and PerValueWeight * ScaleFactor all differ, so a lookup miss or a lost scale factor fails the test.
	constexpr float WeightB = 0.75f;
	constexpr float ScaleFactor = 0.5f;
	constexpr float ScaledPerValueWeight = PerValueWeight * ScaleFactor;

	for (EBoneTransformType TransformType : UE::UAF::Tests::AllBoneTransformTypes())
	{
		INFO("TransformType=" << static_cast<int32>(TransformType));
		CheckInterpolate(*NamedSet, TransformType, PerValueWeights, WeightB, ScaleFactor, ScaledPerValueWeight, ScaledPerValueWeight);
	}
}

TEST_CASE("UAF.ValueRuntime.Transformers.PerValueWeights.MissingWeightMapUsesDefaultWeight", "[UAF][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::PerValueWeightTransformerTests;

	ON_SCOPE_EXIT{ CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); };

	TStrongObjectPtr<UAbstractSkeletonSetBinding> SetBinding = BuildCurveAndBoneSetBinding();
	const UUAFAttributeSchema* Schema = SetBinding->GetOrAddAttributeSchema(nullptr);
	REQUIRE(Schema != nullptr);
	const FNamedSetSchema* NamedSet = Schema->FindNamedSet("SetA");
	REQUIRE(NamedSet != nullptr);

	// Only the bone map has a weight map, so the curve map must fall back to the default weight.
	FWeightValueBundleHeap BoneOnlyWeights(*NamedSet);
	REQUIRE(BoneOnlyWeights.FillWeights<FBoneTransformAnimationAttribute>(PerValueWeight) != nullptr);
	REQUIRE(BoneOnlyWeights.FindWeights<FFloatAnimationAttribute>() == nullptr);

	// FInterpolate scales the bone weight, and uses WeightB with no scale for the curve.
	// The scaled bone weight differs from WeightB, so a bone lookup miss fails the test.
	constexpr float InterpolateScaleFactor = 0.8f;
	constexpr float InterpolateBoneWeight = PerValueWeight * InterpolateScaleFactor;

	for (EBoneTransformType TransformType : UE::UAF::Tests::AllBoneTransformTypes())
	{
		INFO("TransformType=" << static_cast<int32>(TransformType));
		CheckAccumulate(*NamedSet, TransformType, BoneOnlyWeights, MissingWeightMapDefaultWeight, MissingWeightMapDefaultWeight, PerValueWeight);
		CheckLayer(*NamedSet, TransformType, BoneOnlyWeights, MissingWeightMapDefaultWeight, MissingWeightMapDefaultWeight, PerValueWeight);
		CheckOverwrite(*NamedSet, TransformType, BoneOnlyWeights, MissingWeightMapDefaultWeight, MissingWeightMapDefaultWeight, PerValueWeight);
		CheckApplyAdditiveSpace(*NamedSet, TransformType, BoneOnlyWeights, MissingWeightMapDefaultWeight, MissingWeightMapDefaultWeight, PerValueWeight);
		CheckInterpolate(*NamedSet, TransformType, BoneOnlyWeights, MissingWeightMapDefaultWeight, InterpolateScaleFactor, MissingWeightMapDefaultWeight, InterpolateBoneWeight);
	}
}
