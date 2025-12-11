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
#include "UAF/Attributes/EngineAttributes.h"
#include "UAF/ValueRuntime/AttributeCollection.h"
#include "UAF/ValueRuntime/AttributeSetMap.h"
#include "UAF/ValueRuntime/IteratorTestUtils.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Package.h"

namespace UE::UAF::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAttributeCollectionTest, "Animation.UAF.Attributes.AttributeCollection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAttributeCollectionTest::RunTest(const FString& InParameters)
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

			FAttributeCollectionHeap Collection(FullBodySet);

			AddErrorIfFalse(Collection.IsEmpty(), TEXT("Attribute collection should be empty"));
			AddErrorIfFalse(Collection.GetNamedSet() == FullBodySet, TEXT("Unexpected named set"));

			FAttributeMappingKey FloatToFloatKey = FAttributeMappingKey::MakeFromTo<FFloatAnimationAttribute, FFloatAnimationAttribute>();
			TAttributeSetMap<FFloatAnimationAttribute>* FloatToFloatMap = Collection.AddSetMap<FFloatAnimationAttribute>(FloatToFloatKey);
			UE_RETURN_ON_ERROR(FloatToFloatMap != nullptr, TEXT("Float->Float map should be valid"));

			FAttributeMappingKey FloatToIntegerKey = FAttributeMappingKey::MakeFromTo<FFloatAnimationAttribute, FIntegerAnimationAttribute>();
			TAttributeSetMap<FIntegerAnimationAttribute>* FloatToIntegerMap = MakeAttributeSetMap<FIntegerAnimationAttribute>(FAttributeSetMap::FConstructArgs(FullBodySet->FindTypedSet<FFloatAnimationAttribute>(), FIntegerAnimationAttribute::StaticStruct(), Collection.GetAllocator()));
			UE_RETURN_ON_ERROR(FloatToIntegerMap != nullptr, TEXT("Float->Integer map should be valid"));
			bool bAdded = Collection.AddSetMap(FloatToIntegerMap);
			UE_RETURN_ON_ERROR(bAdded, TEXT("Float->Integer map should be added"));

			// Can't add twice
			bAdded = Collection.AddSetMap(FloatToIntegerMap);
			AddErrorIfFalse(!bAdded, TEXT("Float->Integer map should not be added"));

			FAttributeMappingKey FloatToStringKey = FAttributeMappingKey::MakeFromTo<FFloatAnimationAttribute, FStringAnimationAttribute>();
			TAttributeSetMap<FStringAnimationAttribute>* FloatToStringMap = Collection.AddSetMap<FStringAnimationAttribute>(FloatToStringKey);
			UE_RETURN_ON_ERROR(FloatToStringMap != nullptr, TEXT("Float->String map should be valid"));

			FAttributeMappingKey TransformToTransformKey = FAttributeMappingKey::MakeFromTo<FBoneTransformAnimationAttribute, FBoneTransformAnimationAttribute>();
			TAttributeSetMap<FBoneTransformAnimationAttribute>* TransformToTransformMap = Collection.AddSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey);
			UE_RETURN_ON_ERROR(TransformToTransformMap != nullptr, TEXT("Transform->Transform map should be valid"));

			FAttributeMappingKey TransformToFloatKey = FAttributeMappingKey::MakeFromTo<FBoneTransformAnimationAttribute, FFloatAnimationAttribute>();
			TAttributeSetMap<FFloatAnimationAttribute>* TransformToFloatMap = Cast<FFloatAnimationAttribute>(Collection.AddSetMap(TransformToFloatKey));
			UE_RETURN_ON_ERROR(TransformToFloatMap != nullptr, TEXT("Transform->Bone map should be valid"));

			TAttributeMap<FFloatAnimationAttribute>* FloatMap = Collection.AddMap<FFloatAnimationAttribute>();
			UE_RETURN_ON_ERROR(FloatMap != nullptr, TEXT("Float map should be valid"));

			TAttributeMap<FBoneTransformAnimationAttribute>* BoneMap = Cast<FBoneTransformAnimationAttribute>(Collection.AddMap(FBoneTransformAnimationAttribute::StaticStruct()));
			UE_RETURN_ON_ERROR(BoneMap != nullptr, TEXT("Bone map should be valid"));

			TAttributeMap<FIntegerAnimationAttribute>* IntMap = MakeAttributeMap<FIntegerAnimationAttribute>(Collection.GetAllocator());
			UE_RETURN_ON_ERROR(IntMap != nullptr, TEXT("Integer map should be valid"));
			bAdded = Collection.AddMap(IntMap);
			UE_RETURN_ON_ERROR(bAdded, TEXT("Integer map should be added"));

			// Can't add twice
			bAdded = Collection.AddMap(IntMap);
			AddErrorIfFalse(!bAdded, TEXT("Integer map should not be added"));

			AddErrorIfFalse(!Collection.IsEmpty(), TEXT("Attribute collection should not be empty"));
			AddErrorIfFalse(Collection.NumSetMaps() == 5, TEXT("Unexpected set map count"));
			AddErrorIfFalse(Collection.NumMaps() == 3, TEXT("Unexpected map count"));

			AddErrorIfFalse(FloatToFloatMap == Collection.FindSetMap<FFloatAnimationAttribute>(FloatToFloatKey), TEXT("Unexpected result from FindSetMap"));
			AddErrorIfFalse(FloatToIntegerMap == Collection.FindSetMap<FIntegerAnimationAttribute>(FloatToIntegerKey), TEXT("Unexpected result from FindSetMap"));
			AddErrorIfFalse(FloatToStringMap == Collection.FindSetMap<FStringAnimationAttribute>(FloatToStringKey), TEXT("Unexpected result from FindSetMap"));
			AddErrorIfFalse(TransformToTransformMap == Collection.FindSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey), TEXT("Unexpected result from FindSetMap"));
			AddErrorIfFalse(TransformToFloatMap == Collection.FindSetMap(TransformToFloatKey), TEXT("Unexpected result from FindSetMap"));
			AddErrorIfFalse(FloatMap == Collection.FindMap<FFloatAnimationAttribute>(), TEXT("Unexpected result from FindMap"));
			AddErrorIfFalse(BoneMap == Collection.FindMap(FBoneTransformAnimationAttribute::StaticStruct()), TEXT("Unexpected result from FindMap"));

			AddErrorIfFalse(Collection.RemoveSetMap(FloatToFloatMap), TEXT("Failed to remove set map"));
			AddErrorIfFalse(Collection.RemoveSetMap(FloatToIntegerKey), TEXT("Failed to remove set map"));
			AddErrorIfFalse(Collection.RemoveSetMap(FloatToStringMap), TEXT("Failed to remove set map"));
			AddErrorIfFalse(Collection.RemoveSetMap(TransformToTransformKey), TEXT("Failed to remove set map"));
			AddErrorIfFalse(Collection.RemoveSetMap(TransformToFloatKey), TEXT("Failed to remove set map"));
			AddErrorIfFalse(Collection.RemoveMap(FloatMap), TEXT("Failed to remove map"));
			AddErrorIfFalse(Collection.RemoveMap(FBoneTransformAnimationAttribute::StaticStruct()), TEXT("Failed to remove map"));
			AddErrorIfFalse(Collection.RemoveMap(IntMap), TEXT("Failed to remove map"));

			AddErrorIfFalse(nullptr == Collection.FindSetMap<FFloatAnimationAttribute>(FloatToFloatKey), TEXT("Unexpected result from FindSetMap"));
			AddErrorIfFalse(nullptr == Collection.FindSetMap<FIntegerAnimationAttribute>(FloatToIntegerKey), TEXT("Unexpected result from FindSetMap"));
			AddErrorIfFalse(nullptr == Collection.FindSetMap<FStringAnimationAttribute>(FloatToStringKey), TEXT("Unexpected result from FindSetMap"));
			AddErrorIfFalse(nullptr == Collection.FindSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey), TEXT("Unexpected result from FindSetMap"));
			AddErrorIfFalse(nullptr == Collection.FindSetMap(TransformToFloatKey), TEXT("Unexpected result from FindSetMap"));
			AddErrorIfFalse(nullptr == Collection.FindMap<FFloatAnimationAttribute>(), TEXT("Unexpected result from FindMap"));
			AddErrorIfFalse(nullptr == Collection.FindMap(FBoneTransformAnimationAttribute::StaticStruct()), TEXT("Unexpected result from FindMap"));

			AddErrorIfFalse(Collection.IsEmpty(), TEXT("Attribute collection should be empty"));
			AddErrorIfFalse(Collection.NumSetMaps() == 0, TEXT("Unexpected set map count"));
			AddErrorIfFalse(Collection.NumMaps() == 0, TEXT("Unexpected map count"));

			FloatToFloatMap = Collection.FindOrAddSetMap<FFloatAnimationAttribute>(FloatToFloatKey);
			UE_RETURN_ON_ERROR(FloatToFloatMap != nullptr, TEXT("Float->Float map should be valid"));

			FloatToIntegerMap = Collection.FindOrAddSetMap<FIntegerAnimationAttribute>(FloatToIntegerKey);
			UE_RETURN_ON_ERROR(FloatToIntegerMap != nullptr, TEXT("Float->Integer map should be valid"));

			FloatToStringMap = Collection.FindOrAddSetMap<FStringAnimationAttribute>(FloatToStringKey);
			UE_RETURN_ON_ERROR(FloatToStringMap != nullptr, TEXT("Float->String map should be valid"));

			TransformToTransformMap = Collection.FindOrAddSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey);
			UE_RETURN_ON_ERROR(TransformToTransformMap != nullptr, TEXT("Transform->Transform map should be valid"));

			TransformToFloatMap = Cast<FFloatAnimationAttribute>(Collection.FindOrAddSetMap(TransformToFloatKey));
			UE_RETURN_ON_ERROR(TransformToFloatMap != nullptr, TEXT("Transform->Bone map should be valid"));

			FloatMap = Collection.FindOrAddMap<FFloatAnimationAttribute>();
			UE_RETURN_ON_ERROR(FloatMap != nullptr, TEXT("Float map should be valid"));

			BoneMap = Cast<FBoneTransformAnimationAttribute>(Collection.FindOrAddMap(FBoneTransformAnimationAttribute::StaticStruct()));
			UE_RETURN_ON_ERROR(BoneMap != nullptr, TEXT("Bone map should be valid"));

			AddErrorIfFalse(!Collection.IsEmpty(), TEXT("Attribute collection should not be empty"));
			AddErrorIfFalse(Collection.NumSetMaps() == 5, TEXT("Unexpected set map count"));
			AddErrorIfFalse(Collection.NumMaps() == 2, TEXT("Unexpected map count"));

			AddErrorIfFalse(FloatToFloatMap == Collection.FindOrAddSetMap<FFloatAnimationAttribute>(FloatToFloatKey), TEXT("Unexpected result from FindOrAddSetMap"));
			AddErrorIfFalse(FloatToIntegerMap == Collection.FindOrAddSetMap<FIntegerAnimationAttribute>(FloatToIntegerKey), TEXT("Unexpected result from FindOrAddSetMap"));
			AddErrorIfFalse(FloatToStringMap == Collection.FindOrAddSetMap<FStringAnimationAttribute>(FloatToStringKey), TEXT("Unexpected result from FindOrAddSetMap"));
			AddErrorIfFalse(TransformToTransformMap == Collection.FindOrAddSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey), TEXT("Unexpected result from FindOrAddSetMap"));
			AddErrorIfFalse(TransformToFloatMap == Collection.FindOrAddSetMap(TransformToFloatKey), TEXT("Unexpected result from FindOrAddSetMap"));
			AddErrorIfFalse(FloatMap == Collection.FindOrAddMap<FFloatAnimationAttribute>(), TEXT("Unexpected result from FindOrAddMap"));
			AddErrorIfFalse(BoneMap == Collection.FindOrAddMap(FBoneTransformAnimationAttribute::StaticStruct()), TEXT("Unexpected result from FindOrAddMap"));

			AddErrorIfFalse(!Collection.IsEmpty(), TEXT("Attribute collection should not be empty"));
			AddErrorIfFalse(Collection.NumSetMaps() == 5, TEXT("Unexpected set map count"));
			AddErrorIfFalse(Collection.NumMaps() == 2, TEXT("Unexpected map count"));

			// Append
			{
				FAttributeCollectionHeap CollectionCopy(FullBodySet);

				for (auto It = Collection.CreateConstSetMapIterator(); It; ++It)
				{
					FAttributeSetMap* SetMapCopy = It.GetMap()->Duplicate(CollectionCopy.GetAllocator());
					const bool bAppended = CollectionCopy.AppendSetMap(SetMapCopy);
					AddErrorIfFalse(bAppended, TEXT("Set map should be appended"));
				}

				for (auto It = Collection.CreateConstMapIterator(); It; ++It)
				{
					FAttributeMap* MapCopy = It.GetMap()->Duplicate(CollectionCopy.GetAllocator());
					const bool bAppended = CollectionCopy.AppendMap(MapCopy);
					AddErrorIfFalse(bAppended, TEXT("Map should be appended"));
				}

				AddErrorIfFalse(CollectionCopy.IsEmpty() == Collection.IsEmpty(), TEXT("Attribute collection should not be empty"));
				AddErrorIfFalse(CollectionCopy.NumSetMaps() == Collection.NumSetMaps(), TEXT("Unexpected set map count"));
				AddErrorIfFalse(CollectionCopy.NumMaps() == Collection.NumMaps(), TEXT("Unexpected map count"));

				TAttributeSetMap<FFloatAnimationAttribute>* FloatToFloatMapCopy = CollectionCopy.FindSetMap<FFloatAnimationAttribute>(FloatToFloatKey);
				UE_RETURN_ON_ERROR(FloatToFloatMapCopy != nullptr, TEXT("Float->Float map should be valid"));

				TAttributeSetMap<FIntegerAnimationAttribute>* FloatToIntegerMapCopy = CollectionCopy.FindSetMap<FIntegerAnimationAttribute>(FloatToIntegerKey);
				UE_RETURN_ON_ERROR(FloatToIntegerMapCopy != nullptr, TEXT("Float->Integer map should be valid"));

				TAttributeSetMap<FStringAnimationAttribute>* FloatToStringMapCopy = CollectionCopy.FindSetMap<FStringAnimationAttribute>(FloatToStringKey);
				UE_RETURN_ON_ERROR(FloatToStringMapCopy != nullptr, TEXT("Float->String map should be valid"));

				TAttributeSetMap<FBoneTransformAnimationAttribute>* TransformToTransformMapCopy = CollectionCopy.FindSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey);
				UE_RETURN_ON_ERROR(TransformToTransformMapCopy != nullptr, TEXT("Transform->Transform map should be valid"));

				TAttributeSetMap<FFloatAnimationAttribute>* TransformToFloatMapCopy = Cast<FFloatAnimationAttribute>(CollectionCopy.FindSetMap(TransformToFloatKey));
				UE_RETURN_ON_ERROR(TransformToFloatMapCopy != nullptr, TEXT("Transform->Bone map should be valid"));

				TAttributeMap<FFloatAnimationAttribute>* FloatMapCopy = CollectionCopy.FindMap<FFloatAnimationAttribute>();
				UE_RETURN_ON_ERROR(FloatMapCopy != nullptr, TEXT("Float map should be valid"));

				TAttributeMap<FBoneTransformAnimationAttribute>* BoneMapCopy = Cast<FBoneTransformAnimationAttribute>(CollectionCopy.FindMap(FBoneTransformAnimationAttribute::StaticStruct()));
				UE_RETURN_ON_ERROR(BoneMapCopy != nullptr, TEXT("Bone map should be valid"));

				AddErrorIfFalse(FloatToFloatMap != FloatToFloatMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(FloatToIntegerMap != FloatToIntegerMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(FloatToStringMap != FloatToStringMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(TransformToTransformMap != TransformToTransformMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(TransformToFloatMap != TransformToFloatMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(FloatMap != FloatMapCopy, TEXT("Name/value map instances should be duplicated"));
				AddErrorIfFalse(BoneMap != BoneMapCopy, TEXT("Name/value map instances should be duplicated"));

				AddErrorIfFalse(FloatToFloatMap->GetTypedSet() == FloatToFloatMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));
				AddErrorIfFalse(FloatToIntegerMap->GetTypedSet() == FloatToIntegerMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));
				AddErrorIfFalse(FloatToStringMap->GetTypedSet() == FloatToStringMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));
				AddErrorIfFalse(TransformToTransformMap->GetTypedSet() == TransformToTransformMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));
				AddErrorIfFalse(TransformToFloatMap->GetTypedSet() == TransformToFloatMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));
			}

			// Copy constructor
			{
				FAttributeCollectionHeap CollectionCopy(Collection);

				AddErrorIfFalse(CollectionCopy.IsEmpty() == Collection.IsEmpty(), TEXT("Attribute collection should not be empty"));
				AddErrorIfFalse(CollectionCopy.NumSetMaps() == Collection.NumSetMaps(), TEXT("Unexpected set map count"));
				AddErrorIfFalse(CollectionCopy.NumMaps() == Collection.NumMaps(), TEXT("Unexpected map count"));

				TAttributeSetMap<FFloatAnimationAttribute>* FloatToFloatMapCopy = CollectionCopy.FindSetMap<FFloatAnimationAttribute>(FloatToFloatKey);
				UE_RETURN_ON_ERROR(FloatToFloatMapCopy != nullptr, TEXT("Float->Float map should be valid"));

				TAttributeSetMap<FIntegerAnimationAttribute>* FloatToIntegerMapCopy = CollectionCopy.FindSetMap<FIntegerAnimationAttribute>(FloatToIntegerKey);
				UE_RETURN_ON_ERROR(FloatToIntegerMapCopy != nullptr, TEXT("Float->Integer map should be valid"));

				TAttributeSetMap<FStringAnimationAttribute>* FloatToStringMapCopy = CollectionCopy.FindSetMap<FStringAnimationAttribute>(FloatToStringKey);
				UE_RETURN_ON_ERROR(FloatToStringMapCopy != nullptr, TEXT("Float->String map should be valid"));

				TAttributeSetMap<FBoneTransformAnimationAttribute>* TransformToTransformMapCopy = CollectionCopy.FindSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey);
				UE_RETURN_ON_ERROR(TransformToTransformMapCopy != nullptr, TEXT("Transform->Transform map should be valid"));

				TAttributeSetMap<FFloatAnimationAttribute>* TransformToFloatMapCopy = Cast<FFloatAnimationAttribute>(CollectionCopy.FindSetMap(TransformToFloatKey));
				UE_RETURN_ON_ERROR(TransformToFloatMapCopy != nullptr, TEXT("Transform->Bone map should be valid"));

				TAttributeMap<FFloatAnimationAttribute>* FloatMapCopy = CollectionCopy.FindMap<FFloatAnimationAttribute>();
				UE_RETURN_ON_ERROR(FloatMapCopy != nullptr, TEXT("Float map should be valid"));

				TAttributeMap<FBoneTransformAnimationAttribute>* BoneMapCopy = Cast<FBoneTransformAnimationAttribute>(CollectionCopy.FindMap(FBoneTransformAnimationAttribute::StaticStruct()));
				UE_RETURN_ON_ERROR(BoneMapCopy != nullptr, TEXT("Bone map should be valid"));

				AddErrorIfFalse(FloatToFloatMap != FloatToFloatMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(FloatToIntegerMap != FloatToIntegerMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(FloatToStringMap != FloatToStringMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(TransformToTransformMap != TransformToTransformMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(TransformToFloatMap != TransformToFloatMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(FloatMap != FloatMapCopy, TEXT("Name/value map instances should be duplicated"));
				AddErrorIfFalse(BoneMap != BoneMapCopy, TEXT("Name/value map instances should be duplicated"));

				AddErrorIfFalse(FloatToFloatMap->GetTypedSet() == FloatToFloatMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));
				AddErrorIfFalse(FloatToIntegerMap->GetTypedSet() == FloatToIntegerMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));
				AddErrorIfFalse(FloatToStringMap->GetTypedSet() == FloatToStringMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));
				AddErrorIfFalse(TransformToTransformMap->GetTypedSet() == TransformToTransformMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));
				AddErrorIfFalse(TransformToFloatMap->GetTypedSet() == TransformToFloatMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));

				// Move constructor
				{
					FAttributeCollectionHeap CollectionMoved(MoveTemp(CollectionCopy));

					AddErrorIfFalse(CollectionCopy.IsEmpty(), TEXT("Attribute collection should be empty"));
					AddErrorIfFalse(!CollectionMoved.IsEmpty(), TEXT("Attribute collection should not be empty"));
					AddErrorIfFalse(CollectionMoved.NumSetMaps() == Collection.NumSetMaps(), TEXT("Unexpected set map count"));
					AddErrorIfFalse(CollectionMoved.NumMaps() == Collection.NumMaps(), TEXT("Unexpected map count"));

					TAttributeSetMap<FFloatAnimationAttribute>* FloatToFloatMapMoved = CollectionMoved.FindSetMap<FFloatAnimationAttribute>(FloatToFloatKey);
					UE_RETURN_ON_ERROR(FloatToFloatMapMoved != nullptr, TEXT("Float->Float map should be valid"));

					TAttributeSetMap<FIntegerAnimationAttribute>* FloatToIntegerMapMoved = CollectionMoved.FindSetMap<FIntegerAnimationAttribute>(FloatToIntegerKey);
					UE_RETURN_ON_ERROR(FloatToIntegerMapMoved != nullptr, TEXT("Float->Integer map should be valid"));

					TAttributeSetMap<FStringAnimationAttribute>* FloatToStringMapMoved = CollectionMoved.FindSetMap<FStringAnimationAttribute>(FloatToStringKey);
					UE_RETURN_ON_ERROR(FloatToStringMapMoved != nullptr, TEXT("Float->String map should be valid"));

					TAttributeSetMap<FBoneTransformAnimationAttribute>* TransformToTransformMapMoved = CollectionMoved.FindSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey);
					UE_RETURN_ON_ERROR(TransformToTransformMapMoved != nullptr, TEXT("Transform->Transform map should be valid"));

					TAttributeSetMap<FFloatAnimationAttribute>* TransformToFloatMapMoved = Cast<FFloatAnimationAttribute>(CollectionMoved.FindSetMap(TransformToFloatKey));
					UE_RETURN_ON_ERROR(TransformToFloatMapMoved != nullptr, TEXT("Transform->Bone map should be valid"));

					TAttributeMap<FFloatAnimationAttribute>* FloatMapMoved = CollectionMoved.FindMap<FFloatAnimationAttribute>();
					UE_RETURN_ON_ERROR(FloatMapMoved != nullptr, TEXT("Float map should be valid"));

					TAttributeMap<FBoneTransformAnimationAttribute>* BoneMapMoved = Cast<FBoneTransformAnimationAttribute>(CollectionMoved.FindMap(FBoneTransformAnimationAttribute::StaticStruct()));
					UE_RETURN_ON_ERROR(BoneMapMoved != nullptr, TEXT("Bone map should be valid"));

					AddErrorIfFalse(FloatToFloatMapMoved == FloatToFloatMapCopy, TEXT("Set map instances should be moved"));
					AddErrorIfFalse(FloatToIntegerMapMoved == FloatToIntegerMapCopy, TEXT("Set map instances should be moved"));
					AddErrorIfFalse(FloatToStringMapMoved == FloatToStringMapCopy, TEXT("Set map instances should be moved"));
					AddErrorIfFalse(TransformToTransformMapMoved == TransformToTransformMapCopy, TEXT("Set map instances should be moved"));
					AddErrorIfFalse(TransformToFloatMapMoved == TransformToFloatMapCopy, TEXT("Set map instances should be moved"));
					AddErrorIfFalse(FloatMapMoved == FloatMapCopy, TEXT("Set map instances should be moved"));
					AddErrorIfFalse(BoneMapMoved == BoneMapCopy, TEXT("Set map instances should be moved"));
				}
			}

			// Copy assignment
			{
				FAttributeCollectionHeap CollectionCopy;
				CollectionCopy = Collection;

				AddErrorIfFalse(CollectionCopy.IsEmpty() == Collection.IsEmpty(), TEXT("Attribute collection should not be empty"));
				AddErrorIfFalse(CollectionCopy.NumSetMaps() == Collection.NumSetMaps(), TEXT("Unexpected set map count"));
				AddErrorIfFalse(CollectionCopy.NumMaps() == Collection.NumMaps(), TEXT("Unexpected map count"));

				TAttributeSetMap<FFloatAnimationAttribute>* FloatToFloatMapCopy = CollectionCopy.FindSetMap<FFloatAnimationAttribute>(FloatToFloatKey);
				UE_RETURN_ON_ERROR(FloatToFloatMapCopy != nullptr, TEXT("Float->Float map should be valid"));

				TAttributeSetMap<FIntegerAnimationAttribute>* FloatToIntegerMapCopy = CollectionCopy.FindSetMap<FIntegerAnimationAttribute>(FloatToIntegerKey);
				UE_RETURN_ON_ERROR(FloatToIntegerMapCopy != nullptr, TEXT("Float->Integer map should be valid"));

				TAttributeSetMap<FStringAnimationAttribute>* FloatToStringMapCopy = CollectionCopy.FindSetMap<FStringAnimationAttribute>(FloatToStringKey);
				UE_RETURN_ON_ERROR(FloatToStringMapCopy != nullptr, TEXT("Float->String map should be valid"));

				TAttributeSetMap<FBoneTransformAnimationAttribute>* TransformToTransformMapCopy = CollectionCopy.FindSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey);
				UE_RETURN_ON_ERROR(TransformToTransformMapCopy != nullptr, TEXT("Transform->Transform map should be valid"));

				TAttributeSetMap<FFloatAnimationAttribute>* TransformToFloatMapCopy = Cast<FFloatAnimationAttribute>(CollectionCopy.FindSetMap(TransformToFloatKey));
				UE_RETURN_ON_ERROR(TransformToFloatMapCopy != nullptr, TEXT("Transform->Bone map should be valid"));

				TAttributeMap<FFloatAnimationAttribute>* FloatMapCopy = CollectionCopy.FindMap<FFloatAnimationAttribute>();
				UE_RETURN_ON_ERROR(FloatMapCopy != nullptr, TEXT("Float map should be valid"));

				TAttributeMap<FBoneTransformAnimationAttribute>* BoneMapCopy = Cast<FBoneTransformAnimationAttribute>(CollectionCopy.FindMap(FBoneTransformAnimationAttribute::StaticStruct()));
				UE_RETURN_ON_ERROR(BoneMapCopy != nullptr, TEXT("Bone map should be valid"));

				AddErrorIfFalse(FloatToFloatMap != FloatToFloatMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(FloatToIntegerMap != FloatToIntegerMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(FloatToStringMap != FloatToStringMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(TransformToTransformMap != TransformToTransformMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(TransformToFloatMap != TransformToFloatMapCopy, TEXT("Set map instances should be duplicated"));
				AddErrorIfFalse(FloatMap != FloatMapCopy, TEXT("Name/value map instances should be duplicated"));
				AddErrorIfFalse(BoneMap != BoneMapCopy, TEXT("Name/value map instances should be duplicated"));

				AddErrorIfFalse(FloatToFloatMap->GetTypedSet() == FloatToFloatMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));
				AddErrorIfFalse(FloatToIntegerMap->GetTypedSet() == FloatToIntegerMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));
				AddErrorIfFalse(FloatToStringMap->GetTypedSet() == FloatToStringMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));
				AddErrorIfFalse(TransformToTransformMap->GetTypedSet() == TransformToTransformMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));
				AddErrorIfFalse(TransformToFloatMap->GetTypedSet() == TransformToFloatMapCopy->GetTypedSet(), TEXT("Typed set mismatched"));

				// Move assignment
				{
					FAttributeCollectionHeap CollectionMoved;
					CollectionMoved = MoveTemp(CollectionCopy);

					AddErrorIfFalse(CollectionCopy.IsEmpty(), TEXT("Attribute collection should be empty"));
					AddErrorIfFalse(!CollectionMoved.IsEmpty(), TEXT("Attribute collection should not be empty"));
					AddErrorIfFalse(CollectionMoved.NumSetMaps() == Collection.NumSetMaps(), TEXT("Unexpected set map count"));
					AddErrorIfFalse(CollectionMoved.NumMaps() == Collection.NumMaps(), TEXT("Unexpected map count"));

					TAttributeSetMap<FFloatAnimationAttribute>* FloatToFloatMapMoved = CollectionMoved.FindSetMap<FFloatAnimationAttribute>(FloatToFloatKey);
					UE_RETURN_ON_ERROR(FloatToFloatMapMoved != nullptr, TEXT("Float->Float map should be valid"));

					TAttributeSetMap<FIntegerAnimationAttribute>* FloatToIntegerMapMoved = CollectionMoved.FindSetMap<FIntegerAnimationAttribute>(FloatToIntegerKey);
					UE_RETURN_ON_ERROR(FloatToIntegerMapMoved != nullptr, TEXT("Float->Integer map should be valid"));

					TAttributeSetMap<FStringAnimationAttribute>* FloatToStringMapMoved = CollectionMoved.FindSetMap<FStringAnimationAttribute>(FloatToStringKey);
					UE_RETURN_ON_ERROR(FloatToStringMapMoved != nullptr, TEXT("Float->String map should be valid"));

					TAttributeSetMap<FBoneTransformAnimationAttribute>* TransformToTransformMapMoved = CollectionMoved.FindSetMap<FBoneTransformAnimationAttribute>(TransformToTransformKey);
					UE_RETURN_ON_ERROR(TransformToTransformMapMoved != nullptr, TEXT("Transform->Transform map should be valid"));

					TAttributeSetMap<FFloatAnimationAttribute>* TransformToFloatMapMoved = Cast<FFloatAnimationAttribute>(CollectionMoved.FindSetMap(TransformToFloatKey));
					UE_RETURN_ON_ERROR(TransformToFloatMapMoved != nullptr, TEXT("Transform->Bone map should be valid"));

					TAttributeMap<FFloatAnimationAttribute>* FloatMapMoved = CollectionMoved.FindMap<FFloatAnimationAttribute>();
					UE_RETURN_ON_ERROR(FloatMapMoved != nullptr, TEXT("Float map should be valid"));

					TAttributeMap<FBoneTransformAnimationAttribute>* BoneMapMoved = Cast<FBoneTransformAnimationAttribute>(CollectionMoved.FindMap(FBoneTransformAnimationAttribute::StaticStruct()));
					UE_RETURN_ON_ERROR(BoneMapMoved != nullptr, TEXT("Bone map should be valid"));

					AddErrorIfFalse(FloatToFloatMapMoved == FloatToFloatMapCopy, TEXT("Set map instances should be moved"));
					AddErrorIfFalse(FloatToIntegerMapMoved == FloatToIntegerMapCopy, TEXT("Set map instances should be moved"));
					AddErrorIfFalse(FloatToStringMapMoved == FloatToStringMapCopy, TEXT("Set map instances should be moved"));
					AddErrorIfFalse(TransformToTransformMapMoved == TransformToTransformMapCopy, TEXT("Set map instances should be moved"));
					AddErrorIfFalse(TransformToFloatMapMoved == TransformToFloatMapCopy, TEXT("Set map instances should be moved"));
					AddErrorIfFalse(FloatMapMoved == FloatMapCopy, TEXT("Name/value map instances should be moved"));
					AddErrorIfFalse(BoneMapMoved == BoneMapCopy, TEXT("Name/value map instances should be moved"));
				}
			}

			// Iterators (set map)
			{
				const auto GetSetMapKeyProjection = [](const typename FAttributeCollection::FSetMapIterator& It) { return It.GetKey(); };
				const auto GetSetMapKeyProjectionConst = [](const typename FAttributeCollection::FConstSetMapIterator& It) { return It.GetKey(); };
				const auto GetSetMapAttributeTypeProjection = [](const typename FAttributeCollection::FSetMapIterator& It) { return It.GetAttributeType(); };
				const auto GetSetMapAttributeTypeProjectionConst = [](const typename FAttributeCollection::FConstSetMapIterator& It) { return It.GetAttributeType(); };
				const auto GetSetMapProjection = [](const typename FAttributeCollection::FSetMapIterator& It) { return It.GetMap(); };
				const auto GetSetMapProjectionConst = [](const typename FAttributeCollection::FConstSetMapIterator& It) { return It.GetMap(); };

				AddErrorIfFalse(IteratorSize(Collection.CreateSetMapIterator()) == 5, TEXT("Iterator did not have expected size"));
				AddErrorIfFalse(IteratorSize(Collection.CreateConstSetMapIterator()) == 5, TEXT("Iterator did not have expected size"));

				AddErrorIfFalse(IteratorSortedByPredicate(Collection.CreateSetMapIterator(), GetSetMapKeyProjection, TLess<FAttributeMappingKey>()), TEXT("Iterator should be sorted"));
				AddErrorIfFalse(IteratorSortedByPredicate(Collection.CreateConstSetMapIterator(), GetSetMapKeyProjectionConst, TLess<FAttributeMappingKey>()), TEXT("Iterator should be sorted"));

				AddErrorIfFalse(FindWithBy(Collection.CreateSetMapIterator(), FloatToFloatMap->GetTypedSet()->GetType(), GetSetMapAttributeTypeProjection), TEXT("Iterator did not contain expected attribute type"));
				AddErrorIfFalse(FindWithBy(Collection.CreateSetMapIterator(), FloatToIntegerMap->GetTypedSet()->GetType(), GetSetMapAttributeTypeProjection), TEXT("Iterator did not contain expected attribute type"));
				AddErrorIfFalse(FindWithBy(Collection.CreateSetMapIterator(), FloatToStringMap->GetTypedSet()->GetType(), GetSetMapAttributeTypeProjection), TEXT("Iterator did not contain expected attribute type"));
				AddErrorIfFalse(FindWithBy(Collection.CreateSetMapIterator(), TransformToTransformMap->GetTypedSet()->GetType(), GetSetMapAttributeTypeProjection), TEXT("Iterator did not contain expected attribute type"));
				AddErrorIfFalse(FindWithBy(Collection.CreateSetMapIterator(), TransformToFloatMap->GetTypedSet()->GetType(), GetSetMapAttributeTypeProjection), TEXT("Iterator did not contain expected attribute type"));

				AddErrorIfFalse(FindWithBy(Collection.CreateSetMapIterator(), FloatToFloatMap, GetSetMapProjection), TEXT("Iterator did not contain expected set map"));
				AddErrorIfFalse(FindWithBy(Collection.CreateSetMapIterator(), FloatToIntegerMap, GetSetMapProjection), TEXT("Iterator did not contain expected set map"));
				AddErrorIfFalse(FindWithBy(Collection.CreateSetMapIterator(), FloatToStringMap, GetSetMapProjection), TEXT("Iterator did not contain expected set map"));
				AddErrorIfFalse(FindWithBy(Collection.CreateSetMapIterator(), TransformToTransformMap, GetSetMapProjection), TEXT("Iterator did not contain expected set map"));
				AddErrorIfFalse(FindWithBy(Collection.CreateSetMapIterator(), TransformToFloatMap, GetSetMapProjection), TEXT("Iterator did not contain expected set map"));

				AddErrorIfFalse(FindWithBy(Collection.CreateConstSetMapIterator(), FloatToFloatMap->GetTypedSet()->GetType(), GetSetMapAttributeTypeProjectionConst), TEXT("Iterator did not contain expected attribute type"));
				AddErrorIfFalse(FindWithBy(Collection.CreateConstSetMapIterator(), FloatToIntegerMap->GetTypedSet()->GetType(), GetSetMapAttributeTypeProjectionConst), TEXT("Iterator did not contain expected attribute type"));
				AddErrorIfFalse(FindWithBy(Collection.CreateConstSetMapIterator(), FloatToStringMap->GetTypedSet()->GetType(), GetSetMapAttributeTypeProjectionConst), TEXT("Iterator did not contain expected attribute type"));
				AddErrorIfFalse(FindWithBy(Collection.CreateConstSetMapIterator(), TransformToTransformMap->GetTypedSet()->GetType(), GetSetMapAttributeTypeProjectionConst), TEXT("Iterator did not contain expected attribute type"));
				AddErrorIfFalse(FindWithBy(Collection.CreateConstSetMapIterator(), TransformToFloatMap->GetTypedSet()->GetType(), GetSetMapAttributeTypeProjectionConst), TEXT("Iterator did not contain expected attribute type"));

				AddErrorIfFalse(FindWithBy(Collection.CreateConstSetMapIterator(), FloatToFloatMap, GetSetMapProjectionConst), TEXT("Iterator did not contain expected set map"));
				AddErrorIfFalse(FindWithBy(Collection.CreateConstSetMapIterator(), FloatToIntegerMap, GetSetMapProjectionConst), TEXT("Iterator did not contain expected set map"));
				AddErrorIfFalse(FindWithBy(Collection.CreateConstSetMapIterator(), FloatToStringMap, GetSetMapProjectionConst), TEXT("Iterator did not contain expected set map"));
				AddErrorIfFalse(FindWithBy(Collection.CreateConstSetMapIterator(), TransformToTransformMap, GetSetMapProjectionConst), TEXT("Iterator did not contain expected set map"));
				AddErrorIfFalse(FindWithBy(Collection.CreateConstSetMapIterator(), TransformToFloatMap, GetSetMapProjectionConst), TEXT("Iterator did not contain expected set map"));
			}

			// Iterators (name/value map)
			{
				const auto GetMapValueTypeProjection = [](const typename FAttributeCollection::FMapIterator& It) { return It.GetValueType(); };
				const auto GetMapValueTypeProjectionConst = [](const typename FAttributeCollection::FConstMapIterator& It) { return It.GetValueType(); };
				const auto GetMapProjection = [](const typename FAttributeCollection::FMapIterator& It) { return It.GetMap(); };
				const auto GetMapProjectionConst = [](const typename FAttributeCollection::FConstMapIterator& It) { return It.GetMap(); };

				AddErrorIfFalse(IteratorSize(Collection.CreateMapIterator()) == 2, TEXT("Iterator did not have expected size"));
				AddErrorIfFalse(IteratorSize(Collection.CreateConstMapIterator()) == 2, TEXT("Iterator did not have expected size"));

				AddErrorIfFalse(IteratorSortedByPredicate(Collection.CreateMapIterator(), GetMapValueTypeProjection, TLess<UScriptStruct*>()), TEXT("Iterator should be sorted"));
				AddErrorIfFalse(IteratorSortedByPredicate(Collection.CreateConstMapIterator(), GetMapValueTypeProjectionConst, TLess<UScriptStruct*>()), TEXT("Iterator should be sorted"));

				AddErrorIfFalse(FindWithBy(Collection.CreateMapIterator(), FloatMap, GetMapProjection), TEXT("Iterator did not contain expected map"));
				AddErrorIfFalse(FindWithBy(Collection.CreateMapIterator(), BoneMap, GetMapProjection), TEXT("Iterator did not contain expected map"));

				AddErrorIfFalse(FindWithBy(Collection.CreateConstMapIterator(), FloatMap, GetMapProjectionConst), TEXT("Iterator did not contain expected map"));
				AddErrorIfFalse(FindWithBy(Collection.CreateConstMapIterator(), BoneMap, GetMapProjectionConst), TEXT("Iterator did not contain expected map"));
			}
		}

		return true;
	}
}

#endif	// WITH_DEV_AUTOMATION_TESTS
