// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "Animation/BuiltInAttributeTypes.h"
#include "Animation/Skeleton.h"
#include "Transformers/TransformerTestUtil.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetCollection.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/Attributes/UAFAttributeSchema.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "UAF/ValueRuntime/WeightValueBundle.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include <catch2/catch_test_macros.hpp>

#include <type_traits>

namespace UE::UAF::WeightValueBundleTests
{
	// Builds a binding whose SetA named set holds three bones and one float attribute.
	// The binding owns the attribute schema, so the caller keeps the binding alive while it uses the named set.
	TStrongObjectPtr<UAbstractSkeletonSetBinding> MakeWeightTestBinding()
	{
		TValueOrError<TStrongObjectPtr<UAbstractSkeletonSetBinding>, FString> SetBindingResult = Tests::BuildSetBinding([](TNonNullPtr<USkeleton> Skeleton)
			{
				// GetReferenceSkeleton() returns a const reference, and FReferenceSkeletonModifier needs a mutable one.
				// The modifier rebuilds the skeleton when it goes out of scope.
				FReferenceSkeleton& RefSkeleton = const_cast<FReferenceSkeleton&>(Skeleton->GetReferenceSkeleton());
				FReferenceSkeletonModifier SkeletonModifier(RefSkeleton, Skeleton);
				SkeletonModifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
				SkeletonModifier.Add(FMeshBoneInfo(TEXT("Pelvis"), TEXT("Pelvis"), 0), FTransform::Identity);
				SkeletonModifier.Add(FMeshBoneInfo(TEXT("Head"), TEXT("Head"), 1), FTransform::Identity);
			});
		REQUIRE_MESSAGE((SetBindingResult.HasError() ? *SetBindingResult.GetError() : *FString()), !SetBindingResult.HasError());

		TStrongObjectPtr<UAbstractSkeletonSetBinding> SetBinding = SetBindingResult.GetValue();
		const FUAFSetGuid SetAGuid = SetBinding->GetSetCollection()->FindSetGuid(TEXT("SetA"));
		SetBinding->AddBoneToSet(TEXT("Root"), SetAGuid);
		SetBinding->AddBoneToSet(TEXT("Pelvis"), SetAGuid);
		SetBinding->AddBoneToSet(TEXT("Head"), SetAGuid);
		SetBinding->AddAttributeToSet(TEXT("AttrFloat0"), FFloatAnimationAttribute::StaticStruct(), SetAGuid);
		return SetBinding;
	}

	// Returns the SetA named set of the binding.
	const FNamedSetSchema& GetWeightTestNamedSet(const TStrongObjectPtr<UAbstractSkeletonSetBinding>& SetBinding)
	{
		const UUAFAttributeSchema* Schema = SetBinding->GetOrAddAttributeSchema(nullptr);
		REQUIRE_MESSAGE("Attribute schema should be valid", Schema != nullptr);

		const FNamedSetSchema* NamedSet = Schema->FindNamedSet(TEXT("SetA"));
		REQUIRE_MESSAGE("SetA named set should be valid", NamedSet != nullptr);
		REQUIRE_MESSAGE("SetA named set should hold bones", NamedSet->FindTypedSet<FBoneTransformAnimationAttribute>() != nullptr);
		REQUIRE_MESSAGE("SetA named set should hold floats", NamedSet->FindTypedSet<FFloatAnimationAttribute>() != nullptr);
		return *NamedSet;
	}

	// Returns true when the map holds at least one weight and every weight equals ExpectedWeight.
	// An empty map returns false, so a map with the wrong size cannot pass a value check.
	bool AreAllWeightsEqual(const TBoundValueMap<FFloatAnimationAttribute>& Weights, float ExpectedWeight)
	{
		if (Weights.Num() == 0)
		{
			return false;
		}

		for (FAttributeSetIndex SetIndex(0); SetIndex < Weights.Num(); ++SetIndex)
		{
			if (Weights.GetValue(SetIndex).Value != ExpectedWeight)
			{
				return false;
			}
		}

		return true;
	}

	template<typename BundleType, typename = void>
	struct TCanCastToWeights : std::false_type {};

	template<typename BundleType>
	struct TCanCastToWeights<BundleType, std::void_t<decltype(FWeightValueBundle::From(std::declval<BundleType&>()))>> : std::true_type {};

	template<typename BundleType, typename = void>
	struct TCanAssignToWeights : std::false_type {};

	template<typename BundleType>
	struct TCanAssignToWeights<BundleType, std::void_t<decltype(std::declval<FWeightValueBundleHeap&>() = std::declval<BundleType>())>> : std::true_type {};

	// A pose bundle shares the key of the float curve map with a weight bundle.
	// A cast or an assignment from a pose would read curve values as curve weights, so neither compiles.
	static_assert(TCanCastToWeights<FValueBundleHeap>::value, "From() must accept a plain value bundle");
	static_assert(TCanCastToWeights<const FValueBundleHeap>::value, "From() must accept a const plain value bundle");
	static_assert(!TCanCastToWeights<FPoseValueBundleHeap>::value, "From() must reject a pose bundle");
	static_assert(!TCanCastToWeights<const FPoseValueBundleHeap>::value, "From() must reject a const pose bundle");
	static_assert(TCanAssignToWeights<const FValueBundleHeap&>::value, "A weight bundle must accept a plain value bundle");
	static_assert(!TCanAssignToWeights<const FPoseValueBundleHeap&>::value, "A weight bundle must reject a pose bundle");
	static_assert(!TCanAssignToWeights<FPoseValueBundleHeap&&>::value, "A weight bundle must reject a moved pose bundle");
}

TEST_CASE("UAF.ValueRuntime.WeightValueBundle.InitWeights", "[UAF][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::WeightValueBundleTests;

	ON_SCOPE_EXIT{ CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); };

	TStrongObjectPtr<UAbstractSkeletonSetBinding> SetBinding = MakeWeightTestBinding();
	const FNamedSetSchema& NamedSet = GetWeightTestNamedSet(SetBinding);

	FWeightValueBundleHeap Weights(NamedSet);
	CHECK_MESSAGE("A new weight bundle should be empty", Weights.IsEmpty());

	// The value transformers find each weight map by its (AttributeType -> FFloatAnimationAttribute) key, so every typed set needs one.
	Weights.InitWeights(0.5f);
	CHECK_EQUAL(Weights.GetBoundValueMaps().Num(), NamedSet.NumTypedSets());

	for (auto It = NamedSet.CreateTypedSetIterator(); It; ++It)
	{
		const FTypedSetSchema& TypedSet = *It;

		const FAttributeMappingKey TransformerKey = FAttributeMappingKey::MakeFromTo(TypedSet.GetType(), FFloatAnimationAttribute::StaticStruct());
		const TBoundValueMap<FFloatAnimationAttribute>* TypedWeights = Weights.FindWeights(TypedSet.GetType());
		REQUIRE_MESSAGE("Every typed set should have a weight map", TypedWeights != nullptr);
		CHECK_MESSAGE("The weight map should use the transformer mapping key", TypedWeights->GetMappingKey() == TransformerKey);
		CHECK_MESSAGE("The weight map should be indexed by its typed set", &TypedWeights->GetTypedSet() == &TypedSet);
		CHECK_EQUAL(TypedWeights->Num(), TypedSet.Num());
		CHECK_MESSAGE("Every weight should have the initial value", AreAllWeightsEqual(*TypedWeights, 0.5f));
	}

	// A second init replaces the weights and does not add more maps.
	Weights.InitWeights(1.0f);
	CHECK_EQUAL(Weights.GetBoundValueMaps().Num(), NamedSet.NumTypedSets());

	const TBoundValueMap<FFloatAnimationAttribute>* BoneWeights = Weights.FindWeights<FBoneTransformAnimationAttribute>();
	REQUIRE(BoneWeights != nullptr);
	CHECK_EQUAL(BoneWeights->Num(), 3);
	CHECK_MESSAGE("Bone weights should have the new value", AreAllWeightsEqual(*BoneWeights, 1.0f));

	const TBoundValueMap<FFloatAnimationAttribute>* FloatWeights = Weights.FindWeights<FFloatAnimationAttribute>();
	REQUIRE(FloatWeights != nullptr);
	CHECK_MESSAGE("Float weights should have the new value", AreAllWeightsEqual(*FloatWeights, 1.0f));
}

TEST_CASE("UAF.ValueRuntime.WeightValueBundle.InitWeightsKeepsUnboundValues", "[UAF][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::WeightValueBundleTests;

	ON_SCOPE_EXIT{ CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); };

	TStrongObjectPtr<UAbstractSkeletonSetBinding> SetBinding = MakeWeightTestBinding();
	const FNamedSetSchema& NamedSet = GetWeightTestNamedSet(SetBinding);

	FWeightValueBundleHeap Weights(NamedSet);
	TUnboundValueMap<FFloatAnimationAttribute>* UnboundFloats = Weights.GetUnboundValueMaps().Add<FFloatAnimationAttribute>();
	REQUIRE(UnboundFloats != nullptr);
	REQUIRE(UnboundFloats->Add(TEXT("UnboundCurve"), FFloatAnimationAttribute{ 0.3f }));

	Weights.InitWeights(0.25f);

	const TUnboundValueMap<FFloatAnimationAttribute>* UnboundFloatsAfterInit = Weights.GetUnboundValueMaps().Find<FFloatAnimationAttribute>();
	CHECK_MESSAGE("InitWeights should keep the unbound maps", UnboundFloatsAfterInit == UnboundFloats);
	REQUIRE(UnboundFloatsAfterInit != nullptr);
	REQUIRE(UnboundFloatsAfterInit->Num() == 1);
	CHECK_MESSAGE("InitWeights should keep the unbound values", UnboundFloatsAfterInit->GetValue(0).Value == 0.3f);
	CHECK_EQUAL(Weights.GetBoundValueMaps().Num(), NamedSet.NumTypedSets());
}

TEST_CASE("UAF.ValueRuntime.WeightValueBundle.InitWeightsDropsOtherBoundMaps", "[UAF][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::WeightValueBundleTests;

	ON_SCOPE_EXIT{ CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); };

	TStrongObjectPtr<UAbstractSkeletonSetBinding> SetBinding = MakeWeightTestBinding();
	const FNamedSetSchema& NamedSet = GetWeightTestNamedSet(SetBinding);

	// A bone value map has no weight key, so InitWeights must drop it with the old weights.
	FWeightValueBundleHeap Weights(NamedSet);
	const FAttributeMappingKey BoneValueKey = FAttributeMappingKey::MakeFromTo<FBoneTransformAnimationAttribute>();
	REQUIRE(Weights.GetBoundValueMaps().Add<FBoneTransformAnimationAttribute>(BoneValueKey) != nullptr);

	Weights.InitWeights(1.0f);

	CHECK_MESSAGE("InitWeights should drop a bound map that is not a weight map", Weights.GetBoundValueMaps().Find<FBoneTransformAnimationAttribute>(BoneValueKey) == nullptr);
	CHECK_EQUAL(Weights.GetBoundValueMaps().Num(), NamedSet.NumTypedSets());
}

TEST_CASE("UAF.ValueRuntime.WeightValueBundle.FindOrAddWeights", "[UAF][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::WeightValueBundleTests;

	ON_SCOPE_EXIT{ CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); };

	TStrongObjectPtr<UAbstractSkeletonSetBinding> SetBinding = MakeWeightTestBinding();
	const FNamedSetSchema& NamedSet = GetWeightTestNamedSet(SetBinding);

	// FWeightValueBundleStack allocates its maps on the mem stack, so the mark must outlive the bundle.
	FMemMark MemMark(FMemStack::Get());
	FWeightValueBundleStack Weights(NamedSet);
	CHECK_MESSAGE("An empty bundle should hold no bone weights", Weights.FindWeights<FBoneTransformAnimationAttribute>() == nullptr);
	CHECK_MESSAGE("An empty bundle should hold no float weights", Weights.FindWeights(FFloatAnimationAttribute::StaticStruct()) == nullptr);

	TBoundValueMap<FFloatAnimationAttribute>* BoneWeights = Weights.FindOrAddWeights<FBoneTransformAnimationAttribute>();
	REQUIRE_MESSAGE("FindOrAddWeights should add the bone weights", BoneWeights != nullptr);
	CHECK_EQUAL(BoneWeights->Num(), 3);
	CHECK_MESSAGE("New weights should start at zero", AreAllWeightsEqual(*BoneWeights, 0.0f));
	CHECK_EQUAL(Weights.GetBoundValueMaps().Num(), 1);

	// Every lookup returns the same map.
	const FWeightValueBundle& ConstWeights = Weights;
	CHECK(Weights.FindOrAddWeights<FBoneTransformAnimationAttribute>() == BoneWeights);
	CHECK(Weights.FindOrAddWeights(FBoneTransformAnimationAttribute::StaticStruct()) == BoneWeights);
	CHECK(Weights.FindWeights(FBoneTransformAnimationAttribute::StaticStruct()) == BoneWeights);
	CHECK(ConstWeights.FindWeights<FBoneTransformAnimationAttribute>() == BoneWeights);
	CHECK(ConstWeights.FindWeights(FBoneTransformAnimationAttribute::StaticStruct()) == BoneWeights);
	CHECK_EQUAL(Weights.GetBoundValueMaps().Num(), 1);

	// The UScriptStruct overload adds a new map the same way as the template overload.
	TBoundValueMap<FFloatAnimationAttribute>* FloatWeights = Weights.FindOrAddWeights(FFloatAnimationAttribute::StaticStruct());
	REQUIRE_MESSAGE("FindOrAddWeights should add the float weights", FloatWeights != nullptr);
	CHECK_EQUAL(FloatWeights->Num(), 1);
	CHECK_MESSAGE("New float weights should start at zero", AreAllWeightsEqual(*FloatWeights, 0.0f));
	CHECK(ConstWeights.FindWeights<FFloatAnimationAttribute>() == FloatWeights);
	CHECK_EQUAL(Weights.GetBoundValueMaps().Num(), 2);

	// The named set holds no integer attributes, so there is nothing to weight.
	CHECK_MESSAGE("An attribute type outside the named set should have no weights", Weights.FindOrAddWeights<FIntegerAnimationAttribute>() == nullptr);
	CHECK_MESSAGE("An attribute type outside the named set should have no weights", Weights.FindOrAddWeights(FIntegerAnimationAttribute::StaticStruct()) == nullptr);
	CHECK_EQUAL(Weights.GetBoundValueMaps().Num(), 2);
}

TEST_CASE("UAF.ValueRuntime.WeightValueBundle.FindOrAddWeightsKeepsExistingWeights", "[UAF][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::WeightValueBundleTests;

	ON_SCOPE_EXIT{ CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); };

	TStrongObjectPtr<UAbstractSkeletonSetBinding> SetBinding = MakeWeightTestBinding();
	const FNamedSetSchema& NamedSet = GetWeightTestNamedSet(SetBinding);
	const FAttributeSetIndex HeadIndex = NamedSet.FindTypedSet<FBoneTransformAnimationAttribute>()->FindIndex(TEXT("Head"));
	REQUIRE(HeadIndex.IsValid());

	FWeightValueBundleHeap Weights(NamedSet);
	TBoundValueMap<FFloatAnimationAttribute>* BoneWeights = Weights.FindOrAddWeights<FBoneTransformAnimationAttribute>();
	REQUIRE(BoneWeights != nullptr);
	BoneWeights->SetValue(HeadIndex, FFloatAnimationAttribute{ 0.75f });

	REQUIRE(Weights.FindOrAddWeights<FBoneTransformAnimationAttribute>() == BoneWeights);
	REQUIRE(Weights.FindOrAddWeights(FBoneTransformAnimationAttribute::StaticStruct()) == BoneWeights);

	for (FAttributeSetIndex SetIndex(0); SetIndex < BoneWeights->Num(); ++SetIndex)
	{
		const float ExpectedWeight = SetIndex == HeadIndex ? 0.75f : 0.0f;
		CHECK_MESSAGE("FindOrAddWeights should keep the weights of an existing map", BoneWeights->GetValue(SetIndex).Value == ExpectedWeight);
	}
}

TEST_CASE("UAF.ValueRuntime.WeightValueBundle.FillWeights", "[UAF][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::WeightValueBundleTests;

	ON_SCOPE_EXIT{ CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); };

	TStrongObjectPtr<UAbstractSkeletonSetBinding> SetBinding = MakeWeightTestBinding();
	const FNamedSetSchema& NamedSet = GetWeightTestNamedSet(SetBinding);

	FWeightValueBundleHeap Weights(NamedSet);
	TBoundValueMap<FFloatAnimationAttribute>* BoneWeights = Weights.FillWeights<FBoneTransformAnimationAttribute>(0.5f);
	REQUIRE_MESSAGE("FillWeights should add the bone weights", BoneWeights != nullptr);
	CHECK_EQUAL(BoneWeights->Num(), 3);
	CHECK_MESSAGE("FillWeights should set every new weight", AreAllWeightsEqual(*BoneWeights, 0.5f));
	CHECK(Weights.FindWeights<FBoneTransformAnimationAttribute>() == BoneWeights);

	// A second fill overwrites the weights of the same map.
	CHECK(Weights.FillWeights(FBoneTransformAnimationAttribute::StaticStruct(), 0.25f) == BoneWeights);
	CHECK_MESSAGE("FillWeights should overwrite every existing weight", AreAllWeightsEqual(*BoneWeights, 0.25f));
	CHECK_MESSAGE("FillWeights should add only the requested weight map", Weights.FindWeights<FFloatAnimationAttribute>() == nullptr);
	CHECK_EQUAL(Weights.GetBoundValueMaps().Num(), 1);

	CHECK_MESSAGE("An attribute type outside the named set should have no weights", Weights.FillWeights<FIntegerAnimationAttribute>(1.0f) == nullptr);
	CHECK_MESSAGE("An attribute type outside the named set should have no weights", Weights.FillWeights(FIntegerAnimationAttribute::StaticStruct(), 1.0f) == nullptr);
	CHECK_EQUAL(Weights.GetBoundValueMaps().Num(), 1);
}

TEST_CASE("UAF.ValueRuntime.WeightValueBundle.From", "[UAF][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::WeightValueBundleTests;

	ON_SCOPE_EXIT{ CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); };

	TStrongObjectPtr<UAbstractSkeletonSetBinding> SetBinding = MakeWeightTestBinding();
	const FNamedSetSchema& NamedSet = GetWeightTestNamedSet(SetBinding);

	FValueBundleHeap Bundle(NamedSet);
	FWeightValueBundle& Weights = FWeightValueBundle::From(Bundle);
	CHECK_MESSAGE("From should return the same bundle", static_cast<FValueBundle*>(&Weights) == &Bundle);

	const FValueBundle& ConstBundle = Bundle;
	CHECK_MESSAGE("The const From should return the same bundle", static_cast<const FValueBundle*>(&FWeightValueBundle::From(ConstBundle)) == &Bundle);

	// Code that holds a plain FValueBundle finds the weights by the key that it builds by hand.
	Weights.InitWeights(0.75f);
	const FAttributeMappingKey BoneWeightKey = FAttributeMappingKey::MakeFromTo<FBoneTransformAnimationAttribute, FFloatAnimationAttribute>();
	const TBoundValueMap<FFloatAnimationAttribute>* BoneWeights = Bundle.GetBoundValueMaps().Find<FFloatAnimationAttribute>(BoneWeightKey);
	REQUIRE(BoneWeights != nullptr);
	CHECK_EQUAL(BoneWeights->Num(), 3);
	CHECK_MESSAGE("The plain bundle should see the weights", AreAllWeightsEqual(*BoneWeights, 0.75f));
}
