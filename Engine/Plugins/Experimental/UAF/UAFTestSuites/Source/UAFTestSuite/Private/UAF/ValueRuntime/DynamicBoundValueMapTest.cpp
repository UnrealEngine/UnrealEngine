// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AnimNextTest.h"
#include "TestStructs.h"
#include "Animation/BuiltInAttributeTypes.h"
#include "UAF/AbstractSkeleton/SetBindingFactory.h"
#include "UAF/AbstractSkeleton/SetCollectionFactory.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetCollection.h"
#include "UAF/Attributes/AttributeBindingData.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/BoundValueMap.h"
#include "UAF/ValueRuntime/ValueRuntimeRegistry.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"

namespace UE::UAF::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicBoundValueMapTest, "Animation.UAF.ValueRuntime.DynamicBoundValueMap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FDynamicBoundValueMapTest::RunTest(const FString& InParameters)
	{
		ON_SCOPE_EXIT{ FUtils::CleanupAfterTests(); };

		FAttributeBindingDataPtr BindingData;
		{
			UFactory* BindingFactory = NewObject<UFactory>(GetTransientPackage(), UAbstractSkeletonSetBindingFactory::StaticClass());
			UE_RETURN_ON_ERROR(BindingFactory != nullptr, "Failed to create factory");

			UAbstractSkeletonSetBinding* Binding = CastChecked<UAbstractSkeletonSetBinding>(BindingFactory->FactoryCreateNew(UAbstractSkeletonSetBinding::StaticClass(), GetTransientPackage(), TEXT("TestBindingAsset"), RF_Transient, nullptr, nullptr, NAME_None));
			UE_RETURN_ON_ERROR(Binding != nullptr, "Failed to create binding asset");

			USkeleton* Skeleton = NewObject<USkeleton>(GetTransientPackage(), USkeleton::StaticClass(), TEXT("TestSkeletonAsset"), RF_Transient);
			UE_RETURN_ON_ERROR(Skeleton != nullptr, "Failed to create skeleton asset");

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

			UE_RETURN_ON_ERROR(Skeleton->GetReferenceSkeleton().GetNum() == 7, "Failed to build skeleton asset");

			bool bSuccess = Binding->SetSkeleton(Skeleton);
			UE_RETURN_ON_ERROR(bSuccess, "Failed to set skeleton on our binding");

			UFactory* SecCollectionFactory = NewObject<UFactory>(GetTransientPackage(), UAbstractSkeletonSetCollectionFactory::StaticClass());
			UE_RETURN_ON_ERROR(SecCollectionFactory != nullptr, "Failed to create factory");

			UAbstractSkeletonSetCollection* SetCollection = CastChecked<UAbstractSkeletonSetCollection>(SecCollectionFactory->FactoryCreateNew(UAbstractSkeletonSetCollection::StaticClass(), GetTransientPackage(), TEXT("TestSetCollectionAsset"), RF_Transient, nullptr, nullptr, NAME_None));
			UE_RETURN_ON_ERROR(SetCollection != nullptr, "Failed to create set collection asset");

			FUAFSetGuid FullBodySetGuid = SetCollection->AddSet(TEXT("FullBody"), FUAFSetGuid());
			FUAFSetGuid UpperBodySetGuid = SetCollection->AddSet(TEXT("UpperBody"), FullBodySetGuid);

			bSuccess = Binding->SetSetCollection(SetCollection);
			UE_RETURN_ON_ERROR(bSuccess, "Failed to set set collection on our binding");

			Binding->AddBoneToSet(TEXT("Root"), FullBodySetGuid);
			Binding->AddBoneToSet(TEXT("Pelvis"), FullBodySetGuid);
			Binding->AddBoneToSet(TEXT("Spine_01"), FullBodySetGuid);
			Binding->AddBoneToSet(TEXT("Spine_02"), FullBodySetGuid);
			Binding->AddAttributeToSet(FAnimationAttributeIdentifier(TEXT("Attr0"), INDEX_NONE, NAME_None, FUAFTestAttribute::StaticStruct()), FullBodySetGuid);

			Binding->AddBoneToSet(TEXT("Head"), UpperBodySetGuid);
			Binding->AddBoneToSet(TEXT("LeftArm"), UpperBodySetGuid);
			Binding->AddBoneToSet(TEXT("RightArm"), UpperBodySetGuid);
			Binding->AddAttributeToSet(FAnimationAttributeIdentifier(TEXT("Attr1"), INDEX_NONE, NAME_None, FUAFTestAttribute::StaticStruct()), UpperBodySetGuid);

			BindingData = MakeAttributeBindingData(Binding, nullptr);
			UE_RETURN_ON_ERROR(BindingData.IsValid(), TEXT("Attribute binding data should be valid"));
		}

		{
			FReallocFun Allocator = &FAllocatorTypeTrait<FDefaultAllocator>::Realloc;

			FAttributeNamedSetPtr FullBodySet = BindingData->FindNamedSet(TEXT("FullBody"));
			UE_RETURN_ON_ERROR(FullBodySet.IsValid(), TEXT("FullBody named set should be valid"));

			FAttributeTypedSetPtr FullBodyBoneSet = FullBodySet->FindTypedSet<FBoneTransformAnimationAttribute>();
			UE_RETURN_ON_ERROR(FullBodyBoneSet.IsValid(), TEXT("FullBody bone typed set should be valid"));

			// Bone transform -> Attr value
			{
				FBoundValueMap* BoneToAttrMap = FValueRuntimeRegistry::Get().ConstructBoundValueMap(FBoundValueMap::FConstructArgs(FullBodyBoneSet, FUAFTestAttribute::StaticStruct(), Allocator));

				AddErrorIfFalse(!BoneToAttrMap->IsEmpty(), TEXT("Attribute set map should not be empty"));
				AddErrorIfFalse(BoneToAttrMap->Num() == FullBodyBoneSet->Num(), TEXT("Unexpected set map size"));
				AddErrorIfFalse(BoneToAttrMap->GetValueType() == FUAFTestAttribute::StaticStruct(), TEXT("Unexpected set map value type"));

				FUAFTestAttribute Value0{ 10 };
				FUAFTestAttribute Value1{ 20 };
				BoneToAttrMap->SetValue(FAttributeSetIndex(0), Value0);
				BoneToAttrMap->SetValue(FAttributeSetIndex(1), Value1);

				AddErrorIfFalse(BoneToAttrMap->GetValue<FUAFTestAttribute>(FAttributeSetIndex(0)).Value == Value0.Value, TEXT("Unexpected mapped value"));
				AddErrorIfFalse(BoneToAttrMap->GetValue<FUAFTestAttribute>(FAttributeSetIndex(1)).Value == Value1.Value, TEXT("Unexpected mapped value"));

				FUAFTestAttribute Value2{ true };
				BoneToAttrMap->SetValue(FAttributeSetIndex(2), Value2);

				AddErrorIfFalse(BoneToAttrMap->GetValue<FUAFTestAttribute>(FAttributeSetIndex(2)).Value == Value2.Value, TEXT("Unexpected mapped value"));

				// Copy
				{
					FBoundValueMap* BoneToAttrMapCopy = FValueRuntimeRegistry::Get().ConstructBoundValueMap(FBoundValueMap::FConstructArgs(FullBodyBoneSet, FUAFTestAttribute::StaticStruct(), Allocator));
					BoneToAttrMap->CopyTo(*BoneToAttrMapCopy);

					AddErrorIfFalse(!BoneToAttrMapCopy->IsEmpty(), TEXT("Attribute set map should not be empty"));
					AddErrorIfFalse(BoneToAttrMapCopy->Num() == BoneToAttrMap->Num(), TEXT("Unexpected set map size"));
					AddErrorIfFalse(BoneToAttrMapCopy->GetValueType() == BoneToAttrMap->GetValueType(), TEXT("Unexpected set map value type"));

					AddErrorIfFalse(BoneToAttrMapCopy->GetValue<FUAFTestAttribute>(FAttributeSetIndex(0)).Value == Value0.Value, TEXT("Unexpected mapped value"));
					AddErrorIfFalse(BoneToAttrMapCopy->GetValue<FUAFTestAttribute>(FAttributeSetIndex(1)).Value == Value1.Value, TEXT("Unexpected mapped value"));
					AddErrorIfFalse(BoneToAttrMapCopy->GetValue<FUAFTestAttribute>(FAttributeSetIndex(2)).Value == Value2.Value, TEXT("Unexpected mapped value"));

					ReleaseBoundValueMap(BoneToAttrMapCopy);
				}

				// Duplicate
				{
					FBoundValueMap* BoneToAttrMapCopy = BoneToAttrMap->Duplicate(Allocator);
					
					AddErrorIfFalse(!BoneToAttrMapCopy->IsEmpty(), TEXT("Attribute set map should not be empty"));
					AddErrorIfFalse(BoneToAttrMapCopy->Num() == BoneToAttrMap->Num(), TEXT("Unexpected set map size"));
					AddErrorIfFalse(BoneToAttrMapCopy->GetValueType() == BoneToAttrMap->GetValueType(), TEXT("Unexpected set map value type"));

					AddErrorIfFalse(BoneToAttrMapCopy->GetValue<FUAFTestAttribute>(FAttributeSetIndex(0)).Value == Value0.Value, TEXT("Unexpected mapped value"));
					AddErrorIfFalse(BoneToAttrMapCopy->GetValue<FUAFTestAttribute>(FAttributeSetIndex(1)).Value == Value1.Value, TEXT("Unexpected mapped value"));
					AddErrorIfFalse(BoneToAttrMapCopy->GetValue<FUAFTestAttribute>(FAttributeSetIndex(2)).Value == Value2.Value, TEXT("Unexpected mapped value"));

					ReleaseBoundValueMap(BoneToAttrMapCopy);
				}

				ReleaseBoundValueMap(BoneToAttrMap);
			}
		}

		return true;
	}
}

#endif	// WITH_DEV_AUTOMATION_TESTS
