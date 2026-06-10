// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "Animation/BuiltInAttributeTypes.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetCollection.h"
#include "UAF/Attributes/AttributeBindingData.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/BoundValueMap.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Tests
{
	TEST_CASE("UAF.ValueRuntime.BoundValueMap", "[UAF][unit][MustPass]")
	{
		ON_SCOPE_EXIT{ CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); };

		FAttributeBindingDataPtr BindingData;
		{
			UAbstractSkeletonSetBinding* Binding = NewObject<UAbstractSkeletonSetBinding>(GetTransientPackage(), UAbstractSkeletonSetBinding::StaticClass(), TEXT("TestBindingAsset"), RF_Transient);
			REQUIRE_MESSAGE("Failed to create binding asset", Binding != nullptr);
			Binding->AddDefaultAttributes();

			USkeleton* Skeleton = NewObject<USkeleton>(GetTransientPackage(), USkeleton::StaticClass(), TEXT("TestSkeletonAsset"), RF_Transient);
			REQUIRE_MESSAGE("Failed to create skeleton asset", Skeleton != nullptr);

			{
				// Not terribly clean, we cast away the 'const' to modify the skeleton
				FReferenceSkeleton& RefSkeleton = const_cast<FReferenceSkeleton&>(Skeleton->GetReferenceSkeleton());
				FReferenceSkeletonModifier SkeletonModifier(RefSkeleton, Skeleton);

				SkeletonModifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
				SkeletonModifier.Add(FMeshBoneInfo(TEXT("Pelvis"), TEXT("Root"), 0), FTransform::Identity);
				SkeletonModifier.Add(FMeshBoneInfo(TEXT("Spine_01"), TEXT("Spine_01"), 1), FTransform::Identity);
				SkeletonModifier.Add(FMeshBoneInfo(TEXT("Spine_02"), TEXT("Spine_02"), 2), FTransform::Identity);
				SkeletonModifier.Add(FMeshBoneInfo(TEXT("Head"), TEXT("Head"), 3), FTransform::Identity);
				SkeletonModifier.Add(FMeshBoneInfo(TEXT("LeftArm"), TEXT("LeftArm"), 3), FTransform::Identity);
				SkeletonModifier.Add(FMeshBoneInfo(TEXT("RightArm"), TEXT("RightArm"), 3), FTransform::Identity);

				// When our modifier is destroyed here, it will rebuild the skeleton
			}

			REQUIRE_MESSAGE("Failed to build skeleton asset", Skeleton->GetReferenceSkeleton().GetNum() == 7);

			bool bSuccess = Binding->SetSkeleton(Skeleton);
			REQUIRE_MESSAGE("Failed to set skeleton on our binding", bSuccess);

			UAbstractSkeletonSetCollection* SetCollection = NewObject<UAbstractSkeletonSetCollection>(GetTransientPackage(), UAbstractSkeletonSetCollection::StaticClass(), TEXT("TestSetCollectionAsset"), RF_Transient);
			REQUIRE_MESSAGE("Failed to create set collection asset", SetCollection != nullptr);

			FUAFSetGuid FullBodySetGuid = SetCollection->AddSet(TEXT("FullBody"), FUAFSetGuid());
			FUAFSetGuid UpperBodySetGuid = SetCollection->AddSet(TEXT("UpperBody"), FullBodySetGuid);

			bSuccess = Binding->SetSetCollection(SetCollection);
			REQUIRE_MESSAGE("Failed to set set collection on our binding", bSuccess);

			Binding->AddBoneToSet(TEXT("Root"), FullBodySetGuid);
			Binding->AddBoneToSet(TEXT("Pelvis"), FullBodySetGuid);
			Binding->AddBoneToSet(TEXT("Spine_01"), FullBodySetGuid);
			Binding->AddBoneToSet(TEXT("Spine_02"), FullBodySetGuid);
			Binding->AddAttributeToSet(FAnimationAttributeIdentifier(TEXT("AttrFloat0"), INDEX_NONE, NAME_None, FFloatAnimationAttribute::StaticStruct()), FullBodySetGuid);

			Binding->AddBoneToSet(TEXT("Head"), UpperBodySetGuid);
			Binding->AddBoneToSet(TEXT("LeftArm"), UpperBodySetGuid);
			Binding->AddBoneToSet(TEXT("RightArm"), UpperBodySetGuid);
			Binding->AddAttributeToSet(FAnimationAttributeIdentifier(TEXT("AttrFloat1"), INDEX_NONE, NAME_None, FFloatAnimationAttribute::StaticStruct()), UpperBodySetGuid);

			BindingData = MakeAttributeBindingData(Binding, nullptr);
			REQUIRE_MESSAGE("Attribute binding data should be valid", BindingData.IsValid());
		}

		{
			FReallocFun Allocator = &FAllocatorTypeTrait<FDefaultAllocator>::Realloc;

			FAttributeNamedSetPtr FullBodySet = BindingData->FindNamedSet(TEXT("FullBody"));
			REQUIRE_MESSAGE("FullBody named set should be valid", FullBodySet.IsValid());

			FAttributeTypedSetPtr FullBodyBoneSet = FullBodySet->FindTypedSet<FBoneTransformAnimationAttribute>();
			REQUIRE_MESSAGE("FullBody bone typed set should be valid", FullBodyBoneSet.IsValid());

			// Bone transform -> Float value
			{
				TBoundValueMap<FFloatAnimationAttribute>& BoneToFloatMap = *MakeBoundValueMap<FFloatAnimationAttribute>(FBoundValueMap::FConstructArgs(FullBodyBoneSet, FFloatAnimationAttribute::StaticStruct(), Allocator));

				CHECK_MESSAGE("Attribute set map should not be empty", !BoneToFloatMap.IsEmpty());
				CHECK_MESSAGE("Unexpected set map size", BoneToFloatMap.Num() == FullBodyBoneSet->Num());
				CHECK_MESSAGE("Unexpected set map value type", BoneToFloatMap.GetValueType() == FFloatAnimationAttribute::StaticStruct());

				FFloatAnimationAttribute Value0{ 123.44f };
				FFloatAnimationAttribute Value1{ -123.44f };
				BoneToFloatMap[FAttributeSetIndex(0)] = Value0;
				BoneToFloatMap[FAttributeSetIndex(1)] = Value1;

				CHECK_MESSAGE("Unexpected mapped value", BoneToFloatMap[FAttributeSetIndex(0)].Value == Value0.Value);
				CHECK_MESSAGE("Unexpected mapped value", BoneToFloatMap[FAttributeSetIndex(1)].Value == Value1.Value);

				FFloatAnimationAttribute Value2{ -0.13544f };
				BoneToFloatMap.SetValue(FAttributeSetIndex(2), Value2);

				CHECK_MESSAGE("Unexpected mapped value", BoneToFloatMap.GetValue(FAttributeSetIndex(2)).Value == Value2.Value);

				// Copy
				{
					TBoundValueMap<FFloatAnimationAttribute>& BoneToFloatMapCopy = *MakeBoundValueMap<FFloatAnimationAttribute>(FBoundValueMap::FConstructArgs(FullBodyBoneSet, FFloatAnimationAttribute::StaticStruct(), Allocator));
					BoneToFloatMap.CopyTo(BoneToFloatMapCopy);

					CHECK_MESSAGE("Attribute set map should not be empty", !BoneToFloatMapCopy.IsEmpty());
					CHECK_MESSAGE("Unexpected set map size", BoneToFloatMapCopy.Num() == BoneToFloatMap.Num());
					CHECK_MESSAGE("Unexpected set map value type", BoneToFloatMapCopy.GetValueType() == BoneToFloatMap.GetValueType());

					CHECK_MESSAGE("Unexpected mapped value", BoneToFloatMapCopy[FAttributeSetIndex(0)].Value == Value0.Value);
					CHECK_MESSAGE("Unexpected mapped value", BoneToFloatMapCopy[FAttributeSetIndex(1)].Value == Value1.Value);
					CHECK_MESSAGE("Unexpected mapped value", BoneToFloatMapCopy[FAttributeSetIndex(2)].Value == Value2.Value);

					ReleaseBoundValueMap(&BoneToFloatMapCopy);
				}

				// Duplicate
				{
					TBoundValueMap<FFloatAnimationAttribute>& BoneToFloatMapCopy = *reinterpret_cast<TBoundValueMap<FFloatAnimationAttribute>*>(BoneToFloatMap.Duplicate(Allocator));

					CHECK_MESSAGE("Attribute set map should not be empty", !BoneToFloatMapCopy.IsEmpty());
					CHECK_MESSAGE("Unexpected set map size", BoneToFloatMapCopy.Num() == BoneToFloatMap.Num());
					CHECK_MESSAGE("Unexpected set map value type", BoneToFloatMapCopy.GetValueType() == BoneToFloatMap.GetValueType());

					CHECK_MESSAGE("Unexpected mapped value", BoneToFloatMapCopy[FAttributeSetIndex(0)].Value == Value0.Value);
					CHECK_MESSAGE("Unexpected mapped value", BoneToFloatMapCopy[FAttributeSetIndex(1)].Value == Value1.Value);
					CHECK_MESSAGE("Unexpected mapped value", BoneToFloatMapCopy[FAttributeSetIndex(2)].Value == Value2.Value);

					ReleaseBoundValueMap(&BoneToFloatMapCopy);
				}

				ReleaseBoundValueMap(&BoneToFloatMap);
			}

			// Bone transform -> Bone transform value
			{
				TBoundValueMap<FBoneTransformAnimationAttribute>& BoneToTransformMap = *MakeBoundValueMap<FBoneTransformAnimationAttribute>(FBoundValueMap::FConstructArgs(FullBodyBoneSet, FBoneTransformAnimationAttribute::StaticStruct(), Allocator));

				CHECK_MESSAGE("Attribute set map should not be empty", !BoneToTransformMap.IsEmpty());
				CHECK_MESSAGE("Unexpected set map size", BoneToTransformMap.Num() == FullBodyBoneSet->Num());
				CHECK_MESSAGE("Unexpected set map value type", BoneToTransformMap.GetValueType() == FBoneTransformAnimationAttribute::StaticStruct());

				FBoneTransformAnimationAttribute Value0{ FTransform::Identity };
				FBoneTransformAnimationAttribute Value1{ FTransform(FVector(1.2, 3.4, 5.6)) };
				BoneToTransformMap[FAttributeSetIndex(0)] = Value0;
				BoneToTransformMap[FAttributeSetIndex(1)] = Value1;

				CHECK_MESSAGE("Unexpected mapped value", BoneToTransformMap[FAttributeSetIndex(0)].Value.Equals(Value0.Value));
				CHECK_MESSAGE("Unexpected mapped value", BoneToTransformMap[FAttributeSetIndex(1)].Value.Equals(Value1.Value));

				FBoneTransformAnimationAttribute Value2{ FTransform(FVector(0.233, 331.54, 571.146)) };
				BoneToTransformMap.SetValue(FAttributeSetIndex(2), Value2);

				CHECK_MESSAGE("Unexpected mapped value", BoneToTransformMap.GetValue(FAttributeSetIndex(2)).Value.Equals(Value2.Value));

				// Copy
				{
					TBoundValueMap<FBoneTransformAnimationAttribute>& BoneToTransformMapCopy = *MakeBoundValueMap<FBoneTransformAnimationAttribute>(FBoundValueMap::FConstructArgs(FullBodyBoneSet, FBoneTransformAnimationAttribute::StaticStruct(), Allocator));
					BoneToTransformMap.CopyTo(BoneToTransformMapCopy);

					CHECK_MESSAGE("Attribute set map should not be empty", !BoneToTransformMapCopy.IsEmpty());
					CHECK_MESSAGE("Unexpected set map size", BoneToTransformMapCopy.Num() == BoneToTransformMap.Num());
					CHECK_MESSAGE("Unexpected set map value type", BoneToTransformMapCopy.GetValueType() == BoneToTransformMap.GetValueType());

					CHECK_MESSAGE("Unexpected mapped value", BoneToTransformMapCopy[FAttributeSetIndex(0)].Value.Equals(Value0.Value));
					CHECK_MESSAGE("Unexpected mapped value", BoneToTransformMapCopy[FAttributeSetIndex(1)].Value.Equals(Value1.Value));
					CHECK_MESSAGE("Unexpected mapped value", BoneToTransformMapCopy[FAttributeSetIndex(2)].Value.Equals(Value2.Value));

					ReleaseBoundValueMap(&BoneToTransformMapCopy);
				}

				// Duplicate
				{
					TBoundValueMap<FBoneTransformAnimationAttribute>& BoneToTransformMapCopy = *reinterpret_cast<TBoundValueMap<FBoneTransformAnimationAttribute>*>(BoneToTransformMap.Duplicate(Allocator));

					CHECK_MESSAGE("Attribute set map should not be empty", !BoneToTransformMapCopy.IsEmpty());
					CHECK_MESSAGE("Unexpected set map size", BoneToTransformMapCopy.Num() == BoneToTransformMap.Num());
					CHECK_MESSAGE("Unexpected set map value type", BoneToTransformMapCopy.GetValueType() == BoneToTransformMap.GetValueType());

					CHECK_MESSAGE("Unexpected mapped value", BoneToTransformMapCopy[FAttributeSetIndex(0)].Value.Equals(Value0.Value));
					CHECK_MESSAGE("Unexpected mapped value", BoneToTransformMapCopy[FAttributeSetIndex(1)].Value.Equals(Value1.Value));
					CHECK_MESSAGE("Unexpected mapped value", BoneToTransformMapCopy[FAttributeSetIndex(2)].Value.Equals(Value2.Value));

					ReleaseBoundValueMap(&BoneToTransformMapCopy);
				}

				ReleaseBoundValueMap(&BoneToTransformMap);
			}

			// Bone transform -> String value
			{
				TBoundValueMap<FStringAnimationAttribute>& BoneToStringMap = *MakeBoundValueMap<FStringAnimationAttribute>(FBoundValueMap::FConstructArgs(FullBodyBoneSet, FStringAnimationAttribute::StaticStruct(), Allocator));

				CHECK_MESSAGE("Attribute set map should not be empty", !BoneToStringMap.IsEmpty());
				CHECK_MESSAGE("Unexpected set map size", BoneToStringMap.Num() == FullBodyBoneSet->Num());
				CHECK_MESSAGE("Unexpected set map value type", BoneToStringMap.GetValueType() == FStringAnimationAttribute::StaticStruct());

				FStringAnimationAttribute Value0{ TEXT("FooBar") };
				FStringAnimationAttribute Value1{ TEXT("Sweet123") };
				BoneToStringMap[FAttributeSetIndex(0)] = Value0;
				BoneToStringMap[FAttributeSetIndex(1)] = Value1;

				CHECK_MESSAGE("Unexpected mapped value", BoneToStringMap[FAttributeSetIndex(0)].Value.Equals(Value0.Value));
				CHECK_MESSAGE("Unexpected mapped value", BoneToStringMap[FAttributeSetIndex(1)].Value.Equals(Value1.Value));

				FStringAnimationAttribute Value2{ TEXT("01Wow") };
				BoneToStringMap.SetValue(FAttributeSetIndex(2), Value2);

				CHECK_MESSAGE("Unexpected mapped value", BoneToStringMap.GetValue(FAttributeSetIndex(2)).Value.Equals(Value2.Value));

				// Copy
				{
					TBoundValueMap<FStringAnimationAttribute>& BoneToStringMapCopy = *MakeBoundValueMap<FStringAnimationAttribute>(FBoundValueMap::FConstructArgs(FullBodyBoneSet, FStringAnimationAttribute::StaticStruct(), Allocator));
					BoneToStringMap.CopyTo(BoneToStringMapCopy);

					CHECK_MESSAGE("Attribute set map should not be empty", !BoneToStringMapCopy.IsEmpty());
					CHECK_MESSAGE("Unexpected set map size", BoneToStringMapCopy.Num() == BoneToStringMap.Num());
					CHECK_MESSAGE("Unexpected set map value type", BoneToStringMapCopy.GetValueType() == BoneToStringMap.GetValueType());

					CHECK_MESSAGE("Unexpected mapped value", BoneToStringMapCopy[FAttributeSetIndex(0)].Value.Equals(Value0.Value));
					CHECK_MESSAGE("Unexpected mapped value", BoneToStringMapCopy[FAttributeSetIndex(1)].Value.Equals(Value1.Value));
					CHECK_MESSAGE("Unexpected mapped value", BoneToStringMapCopy[FAttributeSetIndex(2)].Value.Equals(Value2.Value));

					ReleaseBoundValueMap(&BoneToStringMapCopy);
				}

				// Duplicate
				{
					TBoundValueMap<FStringAnimationAttribute>& BoneToStringMapCopy = *reinterpret_cast<TBoundValueMap<FStringAnimationAttribute>*>(BoneToStringMap.Duplicate(Allocator));

					CHECK_MESSAGE("Attribute set map should not be empty", !BoneToStringMapCopy.IsEmpty());
					CHECK_MESSAGE("Unexpected set map size", BoneToStringMapCopy.Num() == BoneToStringMap.Num());
					CHECK_MESSAGE("Unexpected set map value type", BoneToStringMapCopy.GetValueType() == BoneToStringMap.GetValueType());

					CHECK_MESSAGE("Unexpected mapped value", BoneToStringMapCopy[FAttributeSetIndex(0)].Value.Equals(Value0.Value));
					CHECK_MESSAGE("Unexpected mapped value", BoneToStringMapCopy[FAttributeSetIndex(1)].Value.Equals(Value1.Value));
					CHECK_MESSAGE("Unexpected mapped value", BoneToStringMapCopy[FAttributeSetIndex(2)].Value.Equals(Value2.Value));

					ReleaseBoundValueMap(&BoneToStringMapCopy);
				}

				ReleaseBoundValueMap(&BoneToStringMap);
			}
		}
	}
}
