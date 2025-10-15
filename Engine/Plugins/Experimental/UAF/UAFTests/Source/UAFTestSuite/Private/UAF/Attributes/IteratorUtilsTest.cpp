// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AnimNextTest.h"
#include "Animation/BuiltInAttributeTypes.h"
#include "UAF/AbstractSkeleton/SetBindingFactory.h"
#include "UAF/AbstractSkeleton/SetCollectionFactory.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetCollection.h"
#include "UAF/Attributes/AttributeBindingData.h"
#include "UAF/Attributes/AttributeCollection.h"
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/Attributes/IteratorUtils.h"
#include "UAF/Attributes/Transformers/Transformer.h"
#include "UAF/Attributes/Transformers/Sanitize.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"

namespace UE::UAF::Tests
{
	static bool CollectionContains(const FAttributeCollection& Collection, const FAttributeSetMap* SetMap)
	{
		if (SetMap == nullptr)
		{
			return false;
		}

		const FAttributeSetMap* Other = Collection.FindSetMap(SetMap->GetMappingKey());
		return SetMap == Other;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIteratorUtilsInnerJoinTest, "Animation.UAF.Attributes.IteratorUtils.InnerJoin", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FIteratorUtilsInnerJoinTest::RunTest(const FString& InParameters)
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

			SetCollection->AddSet(TEXT("FullBody"), NAME_None);
			SetCollection->AddSet(TEXT("UpperBody"), TEXT("FullBody"));

			bSuccess = Binding->SetSetCollection(SetCollection);
			UE_RETURN_ON_ERROR(bSuccess, "Failed to set set collection on our binding");

			Binding->AddBoneToSet(TEXT("Root"), TEXT("FullBody"));
			Binding->AddBoneToSet(TEXT("Pelvis"), TEXT("FullBody"));
			Binding->AddBoneToSet(TEXT("Spine_01"), TEXT("FullBody"));
			Binding->AddBoneToSet(TEXT("Spine_02"), TEXT("FullBody"));
			Binding->AddAttributeToSet(FAnimationAttributeIdentifier(TEXT("AttrFloat0"), INDEX_NONE, NAME_None, FFloatAnimationAttribute::StaticStruct()), TEXT("FullBody"));

			Binding->AddBoneToSet(TEXT("Head"), TEXT("UpperBody"));
			Binding->AddBoneToSet(TEXT("LeftArm"), TEXT("UpperBody"));
			Binding->AddBoneToSet(TEXT("RightArm"), TEXT("UpperBody"));
			Binding->AddAttributeToSet(FAnimationAttributeIdentifier(TEXT("AttrFloat1"), INDEX_NONE, NAME_None, FFloatAnimationAttribute::StaticStruct()), TEXT("UpperBody"));

			BindingData = MakeAttributeBindingData(*Binding);
			UE_RETURN_ON_ERROR(BindingData.IsValid(), TEXT("Attribute binding data should be valid"));
		}

		{
			FAttributeNamedSetPtr FullBodySet = BindingData->FindNamedSet(TEXT("FullBody"));
			UE_RETURN_ON_ERROR(FullBodySet.IsValid(), TEXT("FullBody named set should be valid"));

			FAttributeCollectionHeap Collection0(FullBodySet);

			AddErrorIfFalse(Collection0.IsEmpty(), TEXT("Attribute collection should be empty"));
			AddErrorIfFalse(Collection0.GetNamedSet() == FullBodySet, TEXT("Unexpected named set"));

			FAttributeMappingKey FloatToFloatKey = FAttributeMappingKey::MakeFromTo<FFloatAnimationAttribute, FFloatAnimationAttribute>();
			TAttributeSetMap<FFloatAnimationAttribute>* FloatToFloatMap0 = Collection0.AddSetMap<FFloatAnimationAttribute>(FloatToFloatKey);
			UE_RETURN_ON_ERROR(FloatToFloatMap0 != nullptr, TEXT("Float->Float map should be valid"));

			FAttributeMappingKey FloatToIntegerKey = FAttributeMappingKey::MakeFromTo<FFloatAnimationAttribute, FIntegerAnimationAttribute>();
			TAttributeSetMap<FIntegerAnimationAttribute>* FloatToIntegerMap0 = Collection0.AddSetMap<FIntegerAnimationAttribute>(FloatToIntegerKey);
			UE_RETURN_ON_ERROR(FloatToIntegerMap0 != nullptr, TEXT("Float->Integer map should be valid"));

			FAttributeMappingKey FloatToStringKey = FAttributeMappingKey::MakeFromTo<FFloatAnimationAttribute, FStringAnimationAttribute>();
			TAttributeSetMap<FStringAnimationAttribute>* FloatToStringMap0 = Collection0.AddSetMap<FStringAnimationAttribute>(FloatToStringKey);
			UE_RETURN_ON_ERROR(FloatToStringMap0 != nullptr, TEXT("Float->String map should be valid"));

			FAttributeMappingKey TransformToTransformKey = FAttributeMappingKey::MakeFromTo<FBoneTransformAnimationAttribute, FBoneTransformAnimationAttribute>();
			TAttributeSetMap<FBoneTransformAnimationAttribute>* TransformToTransformMap0 = Collection0.AddSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey);
			UE_RETURN_ON_ERROR(TransformToTransformMap0 != nullptr, TEXT("Transform->Transform map should be valid"));

			FAttributeMappingKey TransformToFloatKey = FAttributeMappingKey::MakeFromTo<FBoneTransformAnimationAttribute, FFloatAnimationAttribute>();
			TAttributeSetMap<FFloatAnimationAttribute>* TransformToFloatMap0 = Collection0.AddSetMap<FFloatAnimationAttribute>(TransformToFloatKey);
			UE_RETURN_ON_ERROR(TransformToFloatMap0 != nullptr, TEXT("Transform->Bone map should be valid"));

			AddErrorIfFalse(!Collection0.IsEmpty(), TEXT("Attribute collection should not be empty"));
			AddErrorIfFalse(Collection0.NumSetMaps() == 5, TEXT("Unexpected set map count"));

			FAttributeCollectionHeap Collection1(FullBodySet);

			AddErrorIfFalse(Collection1.IsEmpty(), TEXT("Attribute collection should be empty"));
			AddErrorIfFalse(Collection1.GetNamedSet() == FullBodySet, TEXT("Unexpected named set"));

			TAttributeSetMap<FFloatAnimationAttribute>* FloatToFloatMap1 = Collection1.AddSetMap<FFloatAnimationAttribute>(FloatToFloatKey);
			UE_RETURN_ON_ERROR(FloatToFloatMap1 != nullptr, TEXT("Float->Float map should be valid"));

			TAttributeSetMap<FIntegerAnimationAttribute>* FloatToIntegerMap1 = Collection1.AddSetMap<FIntegerAnimationAttribute>(FloatToIntegerKey);
			UE_RETURN_ON_ERROR(FloatToIntegerMap1 != nullptr, TEXT("Float->Integer map should be valid"));

			TAttributeSetMap<FStringAnimationAttribute>* FloatToStringMap1 = Collection1.AddSetMap<FStringAnimationAttribute>(FloatToStringKey);
			UE_RETURN_ON_ERROR(FloatToStringMap1 != nullptr, TEXT("Float->String map should be valid"));

			TAttributeSetMap<FBoneTransformAnimationAttribute>* TransformToTransformMap1 = Collection1.AddSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey);
			UE_RETURN_ON_ERROR(TransformToTransformMap1 != nullptr, TEXT("Transform->Transform map should be valid"));

			TAttributeSetMap<FFloatAnimationAttribute>* TransformToFloatMap1 = Collection1.AddSetMap<FFloatAnimationAttribute>(TransformToFloatKey);
			UE_RETURN_ON_ERROR(TransformToFloatMap1 != nullptr, TEXT("Transform->Bone map should be valid"));

			AddErrorIfFalse(!Collection1.IsEmpty(), TEXT("Attribute collection should not be empty"));
			AddErrorIfFalse(Collection1.NumSetMaps() == 5, TEXT("Unexpected set map count"));

			// Both inputs perfectly match
			{
				int32 NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection1](FAttributeSetMap* Map0, FAttributeSetMap* Map1)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection1, Map1), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetAttributeType() == Map1->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetValueType() == Map1->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection0.CreateSetMapIterator(),
					Collection1.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected InnerJoin iteration result"));

				NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection1](const FAttributeSetMap* Map0, const FAttributeSetMap* Map1)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection1, Map1), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetAttributeType() == Map1->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetValueType() == Map1->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection0.CreateConstSetMapIterator(),
					Collection1.CreateConstSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected InnerJoin iteration result"));

				NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection1](const FAttributeSetMap* Map0, FAttributeSetMap* Map1)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection1, Map1), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetAttributeType() == Map1->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetValueType() == Map1->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection0.CreateConstSetMapIterator(),
					Collection1.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected InnerJoin iteration result"));

				NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection1](FAttributeSetMap* Map0, const FAttributeSetMap* Map1)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection1, Map1), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetAttributeType() == Map1->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetValueType() == Map1->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection0.CreateSetMapIterator(),
					Collection1.CreateConstSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected InnerJoin iteration result"));
			}

			FAttributeCollectionHeap Collection2(FullBodySet);

			AddErrorIfFalse(Collection2.IsEmpty(), TEXT("Attribute collection should be empty"));
			AddErrorIfFalse(Collection2.GetNamedSet() == FullBodySet, TEXT("Unexpected named set"));

			TAttributeSetMap<FFloatAnimationAttribute>* FloatToFloatMap2 = Collection2.AddSetMap<FFloatAnimationAttribute>(FloatToFloatKey);
			UE_RETURN_ON_ERROR(FloatToFloatMap2 != nullptr, TEXT("Float->Float map should be valid"));

			TAttributeSetMap<FBoneTransformAnimationAttribute>* TransformToTransformMap2 = Collection2.AddSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey);
			UE_RETURN_ON_ERROR(TransformToTransformMap2 != nullptr, TEXT("Transform->Transform map should be valid"));

			AddErrorIfFalse(!Collection2.IsEmpty(), TEXT("Attribute collection should not be empty"));
			AddErrorIfFalse(Collection2.NumSetMaps() == 2, TEXT("Unexpected set map count"));

			// First input is shorter and its entries are skipped when missing
			{
				int32 NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection2](FAttributeSetMap* Map2, FAttributeSetMap* Map0)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection2.CreateSetMapIterator(),
					Collection0.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));

				NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection2](const FAttributeSetMap* Map2, const FAttributeSetMap* Map0)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection2.CreateConstSetMapIterator(),
					Collection0.CreateConstSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));

				NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection2](const FAttributeSetMap* Map2, FAttributeSetMap* Map0)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection2.CreateConstSetMapIterator(),
					Collection0.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));

				NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection2](FAttributeSetMap* Map2, const FAttributeSetMap* Map0)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection2.CreateSetMapIterator(),
					Collection0.CreateConstSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));
			}

			// Second input is shorter and its entries are skipped when missing
			{
				int32 NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection2](FAttributeSetMap* Map0, FAttributeSetMap* Map2)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection0.CreateSetMapIterator(),
					Collection2.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));

				NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection2](const FAttributeSetMap* Map0, const FAttributeSetMap* Map2)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection0.CreateConstSetMapIterator(),
					Collection2.CreateConstSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));

				NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection2](const FAttributeSetMap* Map0, FAttributeSetMap* Map2)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection0.CreateConstSetMapIterator(),
					Collection2.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));

				NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection2](FAttributeSetMap* Map0, const FAttributeSetMap* Map2)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection0.CreateSetMapIterator(),
					Collection2.CreateConstSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));
			}

			// 3 input variant
			{
				int32 NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection1, &Collection2](FAttributeSetMap* Map0, FAttributeSetMap* Map1, FAttributeSetMap* Map2)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection1, Map1), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetAttributeType() == Map1->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetValueType() == Map1->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection0.CreateSetMapIterator(),
					Collection1.CreateSetMapIterator(),
					Collection2.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));

				NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection1, &Collection2](FAttributeSetMap* Map0, FAttributeSetMap* Map2, FAttributeSetMap* Map1)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection1, Map1), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetAttributeType() == Map1->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetValueType() == Map1->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection0.CreateSetMapIterator(),
					Collection2.CreateSetMapIterator(),
					Collection1.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));

				NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection1, &Collection2](FAttributeSetMap* Map1, FAttributeSetMap* Map0, FAttributeSetMap* Map2)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection1, Map1), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetAttributeType() == Map1->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetValueType() == Map1->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection1.CreateSetMapIterator(),
					Collection0.CreateSetMapIterator(),
					Collection2.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));

				NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection1, &Collection2](FAttributeSetMap* Map1, FAttributeSetMap* Map2, FAttributeSetMap* Map0)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection1, Map1), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetAttributeType() == Map1->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetValueType() == Map1->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection1.CreateSetMapIterator(),
					Collection2.CreateSetMapIterator(),
					Collection0.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));

				NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection1, &Collection2](FAttributeSetMap* Map2, FAttributeSetMap* Map0, FAttributeSetMap* Map1)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection1, Map1), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetAttributeType() == Map1->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetValueType() == Map1->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection2.CreateSetMapIterator(),
					Collection0.CreateSetMapIterator(),
					Collection1.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));

				NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection1, &Collection2](FAttributeSetMap* Map2, FAttributeSetMap* Map1, FAttributeSetMap* Map0)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection1, Map1), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetAttributeType() == Map1->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetValueType() == Map1->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map2 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected InnerJoin iteration result"));
					},
					Collection2.CreateSetMapIterator(),
					Collection1.CreateSetMapIterator(),
					Collection0.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));
			}

			// Join with a transformer list
			{
				// Use a float transformer
				// We set up Collection0 such that it has two mappings with float values: Transform -> Float and Float -> Float
				// InnerJoin should execute the predicate twice, once for each value type that matches the transformer's value type

				// Dummy float sanitize transformer
				struct FFloatAttributeTransformer_SanitizeTest
				{
					using TransformerType = Transformers::FSanitize;
					using ValueType = FFloatAnimationAttribute;

					static void Transform(FAttributeSetMap* SetMap) {}	// No-op
				};

				// Dummy vector sanitize transformer
				struct FVectorAttributeTransformer_SanitizeTest
				{
					using TransformerType = Transformers::FSanitize;
					using ValueType = FVectorAnimationAttribute;

					static void Transform(FAttributeSetMap* SetMap) {}	// No-op
				};

#ifdef _MSC_VER
	#pragma warning(push)
	#pragma warning(disable : 4191) // unsafe conversion from 'function pointer type A' to 'function pointer type B'
#endif

				FAttributeValueTransformerList TransformerList(Transformers::FSanitize::TransformerName);
				TransformerList.AddTransformer(FFloatAnimationAttribute::StaticStruct(), reinterpret_cast<FRawTransformerFunc>(&FFloatAttributeTransformer_SanitizeTest::Transform));
				TransformerList.AddTransformer(FVectorAnimationAttribute::StaticStruct(), reinterpret_cast<FRawTransformerFunc>(&FVectorAttributeTransformer_SanitizeTest::Transform));

#ifdef _MSC_VER
	#pragma warning(pop)
#endif

				int32 NumPredicateCalls = 0;
				InnerJoinBy(
					FAttributeValueTransformerListWithAttributeCollectionJoinOp(),
					[this, &NumPredicateCalls, &Collection0](FRawTransformerFunc Transformer, FAttributeSetMap* SetMap)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, SetMap), TEXT("Unexpected InnerJoin iteration result"));
						AddErrorIfFalse(SetMap->GetValueType() == FFloatAnimationAttribute::StaticStruct(), TEXT("Unexpected InnerJoin iteration result"));
					},
					TransformerList.CreateTransformerIterator(),
					Collection0.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 2, TEXT("Unexpected InnerJoin iteration result"));
			}
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIteratorUtilsOuterJoinTest, "Animation.UAF.Attributes.IteratorUtils.OuterJoin", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FIteratorUtilsOuterJoinTest::RunTest(const FString& InParameters)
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

			SetCollection->AddSet(TEXT("FullBody"), NAME_None);
			SetCollection->AddSet(TEXT("UpperBody"), TEXT("FullBody"));

			bSuccess = Binding->SetSetCollection(SetCollection);
			UE_RETURN_ON_ERROR(bSuccess, "Failed to set set collection on our binding");

			Binding->AddBoneToSet(TEXT("Root"), TEXT("FullBody"));
			Binding->AddBoneToSet(TEXT("Pelvis"), TEXT("FullBody"));
			Binding->AddBoneToSet(TEXT("Spine_01"), TEXT("FullBody"));
			Binding->AddBoneToSet(TEXT("Spine_02"), TEXT("FullBody"));
			Binding->AddAttributeToSet(FAnimationAttributeIdentifier(TEXT("AttrFloat0"), INDEX_NONE, NAME_None, FFloatAnimationAttribute::StaticStruct()), TEXT("FullBody"));

			Binding->AddBoneToSet(TEXT("Head"), TEXT("UpperBody"));
			Binding->AddBoneToSet(TEXT("LeftArm"), TEXT("UpperBody"));
			Binding->AddBoneToSet(TEXT("RightArm"), TEXT("UpperBody"));
			Binding->AddAttributeToSet(FAnimationAttributeIdentifier(TEXT("AttrFloat1"), INDEX_NONE, NAME_None, FFloatAnimationAttribute::StaticStruct()), TEXT("UpperBody"));

			BindingData = MakeAttributeBindingData(*Binding);
			UE_RETURN_ON_ERROR(BindingData.IsValid(), TEXT("Attribute binding data should be valid"));
		}

		{
			FAttributeNamedSetPtr FullBodySet = BindingData->FindNamedSet(TEXT("FullBody"));
			UE_RETURN_ON_ERROR(FullBodySet.IsValid(), TEXT("FullBody named set should be valid"));

			FAttributeCollectionHeap Collection0(FullBodySet);

			AddErrorIfFalse(Collection0.IsEmpty(), TEXT("Attribute collection should be empty"));
			AddErrorIfFalse(Collection0.GetNamedSet() == FullBodySet, TEXT("Unexpected named set"));

			FAttributeMappingKey FloatToFloatKey = FAttributeMappingKey::MakeFromTo<FFloatAnimationAttribute, FFloatAnimationAttribute>();
			TAttributeSetMap<FFloatAnimationAttribute>* FloatToFloatMap0 = Collection0.AddSetMap<FFloatAnimationAttribute>(FloatToFloatKey);
			UE_RETURN_ON_ERROR(FloatToFloatMap0 != nullptr, TEXT("Float->Float map should be valid"));

			FAttributeMappingKey FloatToIntegerKey = FAttributeMappingKey::MakeFromTo<FFloatAnimationAttribute, FIntegerAnimationAttribute>();
			TAttributeSetMap<FIntegerAnimationAttribute>* FloatToIntegerMap0 = Collection0.AddSetMap<FIntegerAnimationAttribute>(FloatToIntegerKey);
			UE_RETURN_ON_ERROR(FloatToIntegerMap0 != nullptr, TEXT("Float->Integer map should be valid"));

			FAttributeMappingKey FloatToStringKey = FAttributeMappingKey::MakeFromTo<FFloatAnimationAttribute, FStringAnimationAttribute>();
			TAttributeSetMap<FStringAnimationAttribute>* FloatToStringMap0 = Collection0.AddSetMap<FStringAnimationAttribute>(FloatToStringKey);
			UE_RETURN_ON_ERROR(FloatToStringMap0 != nullptr, TEXT("Float->String map should be valid"));

			FAttributeMappingKey TransformToTransformKey = FAttributeMappingKey::MakeFromTo<FBoneTransformAnimationAttribute, FBoneTransformAnimationAttribute>();
			TAttributeSetMap<FBoneTransformAnimationAttribute>* TransformToTransformMap0 = Collection0.AddSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey);
			UE_RETURN_ON_ERROR(TransformToTransformMap0 != nullptr, TEXT("Transform->Transform map should be valid"));

			FAttributeMappingKey TransformToFloatKey = FAttributeMappingKey::MakeFromTo<FBoneTransformAnimationAttribute, FFloatAnimationAttribute>();
			TAttributeSetMap<FFloatAnimationAttribute>* TransformToFloatMap0 = Collection0.AddSetMap<FFloatAnimationAttribute>(TransformToFloatKey);
			UE_RETURN_ON_ERROR(TransformToFloatMap0 != nullptr, TEXT("Transform->Bone map should be valid"));

			AddErrorIfFalse(!Collection0.IsEmpty(), TEXT("Attribute collection should not be empty"));
			AddErrorIfFalse(Collection0.NumSetMaps() == 5, TEXT("Unexpected set map count"));

			FAttributeCollectionHeap Collection1(FullBodySet);

			AddErrorIfFalse(Collection1.IsEmpty(), TEXT("Attribute collection should be empty"));
			AddErrorIfFalse(Collection1.GetNamedSet() == FullBodySet, TEXT("Unexpected named set"));

			TAttributeSetMap<FFloatAnimationAttribute>* FloatToFloatMap1 = Collection1.AddSetMap<FFloatAnimationAttribute>(FloatToFloatKey);
			UE_RETURN_ON_ERROR(FloatToFloatMap1 != nullptr, TEXT("Float->Float map should be valid"));

			TAttributeSetMap<FIntegerAnimationAttribute>* FloatToIntegerMap1 = Collection1.AddSetMap<FIntegerAnimationAttribute>(FloatToIntegerKey);
			UE_RETURN_ON_ERROR(FloatToIntegerMap1 != nullptr, TEXT("Float->Integer map should be valid"));

			TAttributeSetMap<FStringAnimationAttribute>* FloatToStringMap1 = Collection1.AddSetMap<FStringAnimationAttribute>(FloatToStringKey);
			UE_RETURN_ON_ERROR(FloatToStringMap1 != nullptr, TEXT("Float->String map should be valid"));

			TAttributeSetMap<FBoneTransformAnimationAttribute>* TransformToTransformMap1 = Collection1.AddSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey);
			UE_RETURN_ON_ERROR(TransformToTransformMap1 != nullptr, TEXT("Transform->Transform map should be valid"));

			TAttributeSetMap<FFloatAnimationAttribute>* TransformToFloatMap1 = Collection1.AddSetMap<FFloatAnimationAttribute>(TransformToFloatKey);
			UE_RETURN_ON_ERROR(TransformToFloatMap1 != nullptr, TEXT("Transform->Bone map should be valid"));

			AddErrorIfFalse(!Collection1.IsEmpty(), TEXT("Attribute collection should not be empty"));
			AddErrorIfFalse(Collection1.NumSetMaps() == 5, TEXT("Unexpected set map count"));

			// Both inputs perfectly match
			{
				int32 NumPredicateCalls = 0;
				OuterJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection1](FAttributeSetMap* Map0, FAttributeSetMap* Map1)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected OuterJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection1, Map1), TEXT("Unexpected OuterJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetAttributeType() == Map1->GetAttributeType(), TEXT("Unexpected OuterJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetValueType() == Map1->GetValueType(), TEXT("Unexpected OuterJoin iteration result"));
					},
					Collection0.CreateSetMapIterator(),
					Collection1.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected OuterJoin iteration result"));

				NumPredicateCalls = 0;
				OuterJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection1](const FAttributeSetMap* Map0, const FAttributeSetMap* Map1)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected OuterJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection1, Map1), TEXT("Unexpected OuterJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetAttributeType() == Map1->GetAttributeType(), TEXT("Unexpected OuterJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetValueType() == Map1->GetValueType(), TEXT("Unexpected OuterJoin iteration result"));
					},
					Collection0.CreateConstSetMapIterator(),
					Collection1.CreateConstSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected OuterJoin iteration result"));

				NumPredicateCalls = 0;
				OuterJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection1](const FAttributeSetMap* Map0, FAttributeSetMap* Map1)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected OuterJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection1, Map1), TEXT("Unexpected OuterJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetAttributeType() == Map1->GetAttributeType(), TEXT("Unexpected OuterJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetValueType() == Map1->GetValueType(), TEXT("Unexpected OuterJoin iteration result"));
					},
					Collection0.CreateConstSetMapIterator(),
					Collection1.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected OuterJoin iteration result"));

				NumPredicateCalls = 0;
				OuterJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &Collection0, &Collection1](FAttributeSetMap* Map0, const FAttributeSetMap* Map1)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected OuterJoin iteration result"));
						AddErrorIfFalse(CollectionContains(Collection1, Map1), TEXT("Unexpected OuterJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetAttributeType() == Map1->GetAttributeType(), TEXT("Unexpected OuterJoin iteration result"));
						AddErrorIfFalse(Map0 != nullptr && Map1 != nullptr && Map0->GetValueType() == Map1->GetValueType(), TEXT("Unexpected OuterJoin iteration result"));
					},
					Collection0.CreateSetMapIterator(),
					Collection1.CreateConstSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected OuterJoin iteration result"));
			}

			FAttributeCollectionHeap Collection2(FullBodySet);

			AddErrorIfFalse(Collection2.IsEmpty(), TEXT("Attribute collection should be empty"));
			AddErrorIfFalse(Collection2.GetNamedSet() == FullBodySet, TEXT("Unexpected named set"));

			TAttributeSetMap<FFloatAnimationAttribute>* FloatToFloatMap2 = Collection2.AddSetMap<FFloatAnimationAttribute>(FloatToFloatKey);
			UE_RETURN_ON_ERROR(FloatToFloatMap2 != nullptr, TEXT("Float->Float map should be valid"));

			TAttributeSetMap<FBoneTransformAnimationAttribute>* TransformToTransformMap2 = Collection2.AddSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey);
			UE_RETURN_ON_ERROR(TransformToTransformMap2 != nullptr, TEXT("Transform->Transform map should be valid"));

			AddErrorIfFalse(!Collection2.IsEmpty(), TEXT("Attribute collection should not be empty"));
			AddErrorIfFalse(Collection2.NumSetMaps() == 2, TEXT("Unexpected set map count"));

			// First input is shorter and will be padded with null entries
			{
				int32 NumPredicateCalls = 0;
				int32 NumNullEntries = 0;
				OuterJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &NumNullEntries, &Collection0, &Collection2](FAttributeSetMap* Map2, FAttributeSetMap* Map0)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected OuterJoin iteration result"));

						if (Map2 != nullptr)
						{
							AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected OuterJoin iteration result"));
						}
						else
						{
							NumNullEntries++;
							AddErrorIfFalse(Map0 != nullptr, TEXT("Unexpected OuterJoin iteration result"));
						}
					},
					Collection2.CreateSetMapIterator(),
					Collection0.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected OuterJoin iteration result"));
				AddErrorIfFalse(NumNullEntries == 3, TEXT("Unexpected OuterJoin iteration result"));

				NumPredicateCalls = 0;
				NumNullEntries = 0;
				OuterJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &NumNullEntries, &Collection0, &Collection2](const FAttributeSetMap* Map2, const FAttributeSetMap* Map0)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected OuterJoin iteration result"));

						if (Map2 != nullptr)
						{
							AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected OuterJoin iteration result"));
						}
						else
						{
							NumNullEntries++;
							AddErrorIfFalse(Map0 != nullptr, TEXT("Unexpected OuterJoin iteration result"));
						}
					},
					Collection2.CreateConstSetMapIterator(),
					Collection0.CreateConstSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected OuterJoin iteration result"));
				AddErrorIfFalse(NumNullEntries == 3, TEXT("Unexpected OuterJoin iteration result"));

				NumPredicateCalls = 0;
				NumNullEntries = 0;
				OuterJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &NumNullEntries, &Collection0, &Collection2](const FAttributeSetMap* Map2, FAttributeSetMap* Map0)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected OuterJoin iteration result"));

						if (Map2 != nullptr)
						{
							AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected OuterJoin iteration result"));
						}
						else
						{
							NumNullEntries++;
							AddErrorIfFalse(Map0 != nullptr, TEXT("Unexpected OuterJoin iteration result"));
						}
					},
					Collection2.CreateConstSetMapIterator(),
					Collection0.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected OuterJoin iteration result"));
				AddErrorIfFalse(NumNullEntries == 3, TEXT("Unexpected OuterJoin iteration result"));

				NumPredicateCalls = 0;
				NumNullEntries = 0;
				OuterJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &NumNullEntries, &Collection0, &Collection2](FAttributeSetMap* Map2, const FAttributeSetMap* Map0)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected OuterJoin iteration result"));

						if (Map2 != nullptr)
						{
							AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected OuterJoin iteration result"));
						}
						else
						{
							NumNullEntries++;
							AddErrorIfFalse(Map0 != nullptr, TEXT("Unexpected OuterJoin iteration result"));
						}
					},
					Collection2.CreateSetMapIterator(),
					Collection0.CreateConstSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected OuterJoin iteration result"));
				AddErrorIfFalse(NumNullEntries == 3, TEXT("Unexpected OuterJoin iteration result"));
			}

			// Second input is shorter and will be padded with null entries
			{
				int32 NumPredicateCalls = 0;
				int32 NumNullEntries = 0;
				OuterJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &NumNullEntries, &Collection0, &Collection2](FAttributeSetMap* Map0, FAttributeSetMap* Map2)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected OuterJoin iteration result"));

						if (Map2 != nullptr)
						{
							AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected OuterJoin iteration result"));
						}
						else
						{
							NumNullEntries++;
							AddErrorIfFalse(Map0 != nullptr, TEXT("Unexpected OuterJoin iteration result"));
						}
					},
					Collection0.CreateSetMapIterator(),
					Collection2.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected OuterJoin iteration result"));
				AddErrorIfFalse(NumNullEntries == 3, TEXT("Unexpected OuterJoin iteration result"));

				NumPredicateCalls = 0;
				NumNullEntries = 0;
				OuterJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &NumNullEntries, &Collection0, &Collection2](const FAttributeSetMap* Map0, const FAttributeSetMap* Map2)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected OuterJoin iteration result"));

						if (Map2 != nullptr)
						{
							AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected OuterJoin iteration result"));
						}
						else
						{
							NumNullEntries++;
							AddErrorIfFalse(Map0 != nullptr, TEXT("Unexpected OuterJoin iteration result"));
						}
					},
					Collection0.CreateConstSetMapIterator(),
					Collection2.CreateConstSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected OuterJoin iteration result"));
				AddErrorIfFalse(NumNullEntries == 3, TEXT("Unexpected OuterJoin iteration result"));

				NumPredicateCalls = 0;
				NumNullEntries = 0;
				OuterJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &NumNullEntries, &Collection0, &Collection2](const FAttributeSetMap* Map0, FAttributeSetMap* Map2)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected OuterJoin iteration result"));

						if (Map2 != nullptr)
						{
							AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected OuterJoin iteration result"));
						}
						else
						{
							NumNullEntries++;
							AddErrorIfFalse(Map0 != nullptr, TEXT("Unexpected OuterJoin iteration result"));
						}
					},
					Collection0.CreateConstSetMapIterator(),
					Collection2.CreateSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected OuterJoin iteration result"));
				AddErrorIfFalse(NumNullEntries == 3, TEXT("Unexpected OuterJoin iteration result"));

				NumPredicateCalls = 0;
				NumNullEntries = 0;
				OuterJoinBy(
					FAttributeCollectionSetMapJoinOp(),
					[this, &NumPredicateCalls, &NumNullEntries, &Collection0, &Collection2](FAttributeSetMap* Map0, const FAttributeSetMap* Map2)
					{
						NumPredicateCalls++;
						AddErrorIfFalse(CollectionContains(Collection0, Map0), TEXT("Unexpected OuterJoin iteration result"));

						if (Map2 != nullptr)
						{
							AddErrorIfFalse(CollectionContains(Collection2, Map2), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetAttributeType() == Map2->GetAttributeType(), TEXT("Unexpected OuterJoin iteration result"));
							AddErrorIfFalse(Map0 != nullptr && Map0->GetValueType() == Map2->GetValueType(), TEXT("Unexpected OuterJoin iteration result"));
						}
						else
						{
							NumNullEntries++;
							AddErrorIfFalse(Map0 != nullptr, TEXT("Unexpected OuterJoin iteration result"));
						}
					},
					Collection0.CreateSetMapIterator(),
					Collection2.CreateConstSetMapIterator());
				AddErrorIfFalse(NumPredicateCalls == 5, TEXT("Unexpected OuterJoin iteration result"));
				AddErrorIfFalse(NumNullEntries == 3, TEXT("Unexpected OuterJoin iteration result"));
			}

			// Join with a transformer list
			{
				// Use a float transformer
				// We set up Collection0 such that it has two mappings with float values: Transform -> Float and Float -> Float
				// InnerJoin should execute the predicate twice, once for each value type that matches the transformer's value type

				// Dummy float sanitize transformer
				struct FFloatAttributeTransformer_SanitizeTest
				{
					using TransformerType = Transformers::FSanitize;
					using ValueType = FFloatAnimationAttribute;

					static void Transform(FAttributeSetMap* SetMap) {}	// No-op
				};

				// Dummy vector sanitize transformer
				struct FVectorAttributeTransformer_SanitizeTest
				{
					using TransformerType = Transformers::FSanitize;
					using ValueType = FVectorAnimationAttribute;

					static void Transform(FAttributeSetMap* SetMap) {}	// No-op
				};

#ifdef _MSC_VER
	#pragma warning(push)
	#pragma warning(disable : 4191) // unsafe conversion from 'function pointer type A' to 'function pointer type B'
#endif

				FAttributeValueTransformerList TransformerList(Transformers::FSanitize::TransformerName);
				TransformerList.AddTransformer(FFloatAnimationAttribute::StaticStruct(), reinterpret_cast<FRawTransformerFunc>(&FFloatAttributeTransformer_SanitizeTest::Transform));
				TransformerList.AddTransformer(FVectorAnimationAttribute::StaticStruct(), reinterpret_cast<FRawTransformerFunc>(&FVectorAttributeTransformer_SanitizeTest::Transform));

#ifdef _MSC_VER
	#pragma warning(pop)
#endif

				int32 NumPredicateCalls = 0;
				int32 NumNullCollectionEntries = 0;
				int32 NumNullTransformEntries = 0;
				OuterJoinBy(
					FAttributeValueTransformerListWithAttributeCollectionJoinOp(),
					[this, &NumPredicateCalls, &NumNullCollectionEntries, &NumNullTransformEntries, &Collection0](FRawTransformerFunc Transformer, FAttributeSetMap* SetMap)
					{
						NumPredicateCalls++;

						if (SetMap != nullptr)
						{
							AddErrorIfFalse(CollectionContains(Collection0, SetMap), TEXT("Unexpected OuterJoin iteration result"));

							if (Transformer != nullptr)
							{
								AddErrorIfFalse(SetMap->GetValueType() == FFloatAnimationAttribute::StaticStruct(), TEXT("Unexpected OuterJoin iteration result"));
							}
						}
						else
						{
							NumNullCollectionEntries++;
						}

						if (Transformer == nullptr)
						{
							NumNullTransformEntries++;
						}
					},
					TransformerList.CreateTransformerIterator(),
					Collection0.CreateSetMapIterator());

				// [Transformer Value Type, Collection Set Map Value Type]
				// ---
				// [Float, Float->Float]
				// [Float, Bone->Float]
				// [Float, nullptr]
				// [nullptr, Float->Int]
				// [nullptr, Float->String]
				// [nullptr, Bone->Bone]
				// [Vector, nullptr]
				
				AddErrorIfFalse(NumPredicateCalls == 7, TEXT("Unexpected OuterJoin iteration result"));
				AddErrorIfFalse(NumNullCollectionEntries == 2, TEXT("Unexpected OuterJoin iteration result"));
				AddErrorIfFalse(NumNullTransformEntries == 3, TEXT("Unexpected OuterJoin iteration result"));
			}
		}

		return true;
	}
}

#endif	// WITH_DEV_AUTOMATION_TESTS
