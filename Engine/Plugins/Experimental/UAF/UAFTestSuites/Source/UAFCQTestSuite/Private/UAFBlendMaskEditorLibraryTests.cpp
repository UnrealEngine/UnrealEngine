// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include <limits>
#include "Animation/Skeleton.h"
#include "AnimNextTest.h"
#include "CQTest.h"
#include "Editor.h"
#include "HierarchyTable.h"
#include "ObjectTools.h"
#include "SkeletonHierarchyTableType.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetCollection.h"
#include "UAF/BlendMask/UAFAbstractBlendMask.h"
#include "UAF/BlendMask/UAFBlendMaskEditorLibrary.h"
#include "UAF/BlendMask/UAFSkeletonBlendMask.h"
#include "UObject/Package.h"

namespace UE::UAF::Tests
{
	// Reaches the mask's editor-only table, which the library keeps private, to add a curve entry.
	struct FUAFBlendMaskEditorLibraryTestAccess
	{
		static UHierarchyTable* GetTable(UUAFSkeletonBlendMask* BlendMask)
		{
			return BlendMask->Table;
		}
	};
}

TEST_CLASS(FUAFBlendMaskEditorLibraryTests, "Animation.UAF.BlendMask.EditorLibrary")
{
	// The engine's skeletal cube has two bones: Bone01 (the root) and its child Bone02.
	const FName RootBone = FName("Bone01");
	const FName ChildBone = FName("Bone02");
	const FName CurveName = FName("TestCurve");

	UUAFSkeletonBlendMask* BlendMask = nullptr;

	AFTER_EACH()
	{
		// Deleting doesn't collect garbage, and a mask still in memory blocks creating one with its name on the next run.
		UE::UAF::Tests::FUtils::CleanupAfterTests();
		if (BlendMask)
		{
			ObjectTools::DeleteSingleObject(BlendMask);
			BlendMask = nullptr;
		}
		UE::UAF::Tests::FUtils::CleanupAfterTests();
	}

	bool CreateMask(const FString& InAssetName)
	{
		USkeleton* Skeleton = LoadObject<USkeleton>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube_Skeleton.SkeletalCube_Skeleton"));
		if (!Skeleton)
		{
			return false;
		}

		BlendMask = UUAFBlendMaskEditorLibrary::CreateSkeletonBlendMask(TEXT("/Game/UAFBlendMaskEditorLibraryTests"), InAssetName, Skeleton);
		return BlendMask != nullptr;
	}

	// Adds a curve entry without its own weight under the child bone, so the curve inherits the child bone's weight.
	void AddInheritingCurve()
	{
		UHierarchyTable* Table = UE::UAF::Tests::FUAFBlendMaskEditorLibraryTestAccess::GetTable(BlendMask);

		FInstancedStruct TablePayload;
		TablePayload.InitializeAs<FHierarchyTable_TablePayloadType_Skeleton>();
		TablePayload.GetMutable<FHierarchyTable_TablePayloadType_Skeleton>().EntryType = ESkeletonHierarchyTable_TablePayloadEntryType::Curve;

		FHierarchyTableEntryData Entry;
		Entry.Identifier = CurveName;
		Entry.Parent = Table->GetTableEntryIndex(ChildBone);
		Entry.TablePayload = TablePayload;
		Entry.OwnerTable = Table;
		Table->AddEntry(Entry);

		BlendMask->UpdateCachedData();
	}

	// Returns the curve weight the runtime reads, or -1 when the curve isn't in the runtime weights.
	float GetRuntimeCurveWeight() const
	{
		float Weight = -1.0f;
		BlendMask->GetSkeletonCurveWeights().ForEachElement([this, &Weight](const UE::Anim::FCurveElement& Element)
		{
			if (Element.Name == CurveName)
			{
				Weight = Element.Value;
			}
		});
		return Weight;
	}

	TEST_METHOD(CreateSkeletonBlendMask_RuntimeWeightsArePopulated)
	{
		ASSERT_THAT(IsTrue(CreateMask(TEXT("BM_Create"))));

		const TArray<float>& Weights = BlendMask->GetSkeletonBoneWeights();
		ASSERT_THAT(AreEqual(2, Weights.Num()));
		ASSERT_THAT(IsNear(1.0f, Weights[0], KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsNear(1.0f, Weights[1], KINDA_SMALL_NUMBER));
	}

	TEST_METHOD(SetBoneWeight_UpdatesRuntimeWeights)
	{
		ASSERT_THAT(IsTrue(CreateMask(TEXT("BM_Set"))));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::SetBoneWeight(BlendMask, RootBone, 0.0f)));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::SetBoneWeight(BlendMask, ChildBone, 0.5f)));

		const TArray<float>& Weights = BlendMask->GetSkeletonBoneWeights();
		ASSERT_THAT(IsNear(0.0f, Weights[0], KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsNear(0.5f, Weights[1], KINDA_SMALL_NUMBER));
	}

	TEST_METHOD(ClearBoneWeight_UpdatesRuntimeWeights)
	{
		ASSERT_THAT(IsTrue(CreateMask(TEXT("BM_Clear"))));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::SetBoneWeight(BlendMask, RootBone, 0.0f)));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::SetBoneWeight(BlendMask, ChildBone, 0.5f)));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::ClearBoneWeight(BlendMask, ChildBone)));

		ASSERT_THAT(IsNear(0.0f, BlendMask->GetSkeletonBoneWeights()[1], KINDA_SMALL_NUMBER));
	}

	// Undo restores the runtime curve weights too, which the mask's own undo handling rebuilds.
	TEST_METHOD(SetBoneWeight_Undo_RestoresRuntimeWeights)
	{
		ASSERT_THAT(IsTrue(CreateMask(TEXT("BM_Undo"))));
		AddInheritingCurve();
		ASSERT_THAT(IsNear(1.0f, GetRuntimeCurveWeight(), KINDA_SMALL_NUMBER));

		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::SetBoneWeight(BlendMask, ChildBone, 0.25f)));
		ASSERT_THAT(IsNear(0.25f, BlendMask->GetSkeletonBoneWeights()[1], KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsNear(0.25f, GetRuntimeCurveWeight(), KINDA_SMALL_NUMBER));

		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(IsNear(1.0f, BlendMask->GetSkeletonBoneWeights()[1], KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsNear(1.0f, GetRuntimeCurveWeight(), KINDA_SMALL_NUMBER));
	}

	TEST_METHOD(SetBoneWeight_CurveEntry_Fails)
	{
		ASSERT_THAT(IsTrue(CreateMask(TEXT("BM_CurveEntry"))));
		AddInheritingCurve();

		TestRunner->AddExpectedMessagePlain(TEXT("is not a bone in the mask's skeleton"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
		ASSERT_THAT(IsFalse(UUAFBlendMaskEditorLibrary::SetBoneWeight(BlendMask, CurveName, 0.5f)));
		ASSERT_THAT(IsFalse(UUAFBlendMaskEditorLibrary::ClearBoneWeight(BlendMask, CurveName)));
		ASSERT_THAT(IsNear(1.0f, GetRuntimeCurveWeight(), KINDA_SMALL_NUMBER));
	}

	// Duplicating serializes the mask and its table, and PostLoad rebuilds the table against the skeleton, as loading does.
	TEST_METHOD(DuplicateAndPostLoad_PreservesWeights)
	{
		ASSERT_THAT(IsTrue(CreateMask(TEXT("BM_RoundTrip"))));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::SetBoneWeight(BlendMask, RootBone, 0.0f)));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::SetBoneWeight(BlendMask, ChildBone, 0.5f)));

		UUAFSkeletonBlendMask* Copy = DuplicateObject(BlendMask, GetTransientPackage());
		Copy->PostLoad();

		float Weight = -1.0f;
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::GetBoneWeight(Copy, ChildBone, Weight)));
		ASSERT_THAT(IsNear(0.5f, Weight, KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::HasOwnBoneWeight(Copy, ChildBone)));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::HasOwnBoneWeight(Copy, RootBone)));
		ASSERT_THAT(IsNear(0.0f, Copy->GetSkeletonBoneWeights()[0], KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsNear(0.5f, Copy->GetSkeletonBoneWeights()[1], KINDA_SMALL_NUMBER));
	}
};

TEST_CLASS(FUAFAbstractBlendMaskEditorLibraryTests, "Animation.UAF.BlendMask.EditorLibrary.Abstract")
{
	const FName RootSetName = FName("RootSet");
	const FName UpperBodySetName = FName("UpperBody");
	const FName HeadSetName = FName("Head");

	UAbstractSkeletonSetCollection* SetCollection = nullptr;
	UUAFAbstractBlendMask* BlendMask = nullptr;

	AFTER_EACH()
	{
		UE::UAF::Tests::FUtils::CleanupAfterTests();
		if (BlendMask)
		{
			ObjectTools::DeleteSingleObject(BlendMask);
			BlendMask = nullptr;
		}
		if (SetCollection)
		{
			ObjectTools::DeleteSingleObject(SetCollection);
			SetCollection = nullptr;
		}
		UE::UAF::Tests::FUtils::CleanupAfterTests();
	}

	bool CreateAbstractMask(const FString& InAssetName)
	{
		// The mask references its collection, which has to be an asset (public, in a non-transient package).
		const FString CollectionName = InAssetName + TEXT("_Sets");
		UPackage* CollectionPackage = CreatePackage(*(FString(TEXT("/Game/UAFBlendMaskEditorLibraryTests/")) + CollectionName));
		SetCollection = NewObject<UAbstractSkeletonSetCollection>(CollectionPackage, FName(CollectionName), RF_Public | RF_Standalone);
		SetCollection->AddSet(RootSetName);
		const FUAFSetGuid UpperBodyGuid = SetCollection->AddSet(UpperBodySetName);
		SetCollection->AddSet(HeadSetName, UpperBodyGuid);

		BlendMask = UUAFBlendMaskEditorLibrary::CreateAbstractBlendMask(TEXT("/Game/UAFBlendMaskEditorLibraryTests"), InAssetName, SetCollection);
		return BlendMask != nullptr;
	}

	TEST_METHOD(CreateAbstractBlendMask_InitializesSets)
	{
		ASSERT_THAT(IsTrue(CreateAbstractMask(TEXT("ABM_Create"))));

		float Weight = -1.0f;
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::GetSetWeight(BlendMask, RootSetName, Weight)));
		ASSERT_THAT(IsNear(0.0f, Weight, KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::GetSetWeight(BlendMask, UpperBodySetName, Weight)));
		ASSERT_THAT(IsNear(0.0f, Weight, KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::GetSetWeight(BlendMask, HeadSetName, Weight)));
		ASSERT_THAT(IsNear(0.0f, Weight, KINDA_SMALL_NUMBER));

		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::HasOwnSetWeight(BlendMask, RootSetName)));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::HasOwnSetWeight(BlendMask, UpperBodySetName)));
		ASSERT_THAT(IsFalse(UUAFBlendMaskEditorLibrary::HasOwnSetWeight(BlendMask, HeadSetName)));
	}

	TEST_METHOD(CreateAbstractBlendMask_RejectsTransientSetCollection)
	{
		UAbstractSkeletonSetCollection* TransientCollection = NewObject<UAbstractSkeletonSetCollection>(GetTransientPackage(), NAME_None, RF_Transient);
		TransientCollection->AddSet(RootSetName);

		TestRunner->AddExpectedMessagePlain(TEXT("is not an asset"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		BlendMask = UUAFBlendMaskEditorLibrary::CreateAbstractBlendMask(TEXT("/Game/UAFBlendMaskEditorLibraryTests"), TEXT("ABM_Transient"), TransientCollection);
		ASSERT_THAT(IsNull(BlendMask));
	}

	TEST_METHOD(SetAndClearSetWeight_PropagatesAndValidates)
	{
		ASSERT_THAT(IsTrue(CreateAbstractMask(TEXT("ABM_SetClear"))));

		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::SetSetWeight(BlendMask, UpperBodySetName, 0.5f)));

		float Weight = -1.0f;
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::GetSetWeight(BlendMask, HeadSetName, Weight)));
		ASSERT_THAT(IsNear(0.5f, Weight, KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsFalse(UUAFBlendMaskEditorLibrary::HasOwnSetWeight(BlendMask, HeadSetName)));

		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::SetSetWeight(BlendMask, HeadSetName, 0.25f)));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::HasOwnSetWeight(BlendMask, HeadSetName)));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::GetSetWeight(BlendMask, HeadSetName, Weight)));
		ASSERT_THAT(IsNear(0.25f, Weight, KINDA_SMALL_NUMBER));

		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::ClearSetWeight(BlendMask, HeadSetName)));
		ASSERT_THAT(IsFalse(UUAFBlendMaskEditorLibrary::HasOwnSetWeight(BlendMask, HeadSetName)));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::GetSetWeight(BlendMask, HeadSetName, Weight)));
		ASSERT_THAT(IsNear(0.5f, Weight, KINDA_SMALL_NUMBER));

		TestRunner->AddExpectedMessagePlain(TEXT("is outside [0, 1]"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
		ASSERT_THAT(IsFalse(UUAFBlendMaskEditorLibrary::SetSetWeight(BlendMask, UpperBodySetName, 1.5f)));
		ASSERT_THAT(IsFalse(UUAFBlendMaskEditorLibrary::SetSetWeight(BlendMask, UpperBodySetName, std::numeric_limits<float>::quiet_NaN())));

		TestRunner->AddExpectedMessagePlain(TEXT("is a root set"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		ASSERT_THAT(IsFalse(UUAFBlendMaskEditorLibrary::ClearSetWeight(BlendMask, UpperBodySetName)));
	}

	TEST_METHOD(SetSetWeight_Undo_RestoresPreviousWeight)
	{
		ASSERT_THAT(IsTrue(CreateAbstractMask(TEXT("ABM_Undo"))));

		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::SetSetWeight(BlendMask, UpperBodySetName, 0.5f)));
		float Weight = -1.0f;
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::GetSetWeight(BlendMask, HeadSetName, Weight)));
		ASSERT_THAT(IsNear(0.5f, Weight, KINDA_SMALL_NUMBER));

		ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::GetSetWeight(BlendMask, UpperBodySetName, Weight)));
		ASSERT_THAT(IsNear(0.0f, Weight, KINDA_SMALL_NUMBER));
		ASSERT_THAT(IsTrue(UUAFBlendMaskEditorLibrary::GetSetWeight(BlendMask, HeadSetName, Weight)));
		ASSERT_THAT(IsNear(0.0f, Weight, KINDA_SMALL_NUMBER));
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
