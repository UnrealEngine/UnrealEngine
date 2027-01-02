// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

// Cloth sources only carry render data in editor builds (built through the DDC), which the merged LOD count depends on
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AssetCompilingManager.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableFleshSimulationModel.h"
#include "ChaosFlesh/FleshAsset.h"
#include "Containers/ArrayView.h"
#include "Engine/RendererSettings.h"
#include "GeometryCollection/Facades/CollectionTransformSourceFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/Guid.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Templates/UniquePtr.h"
#include "Tests/DeformableEngineTestUtils.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Chaos::Deformable::Private::AssetBuildTests
{
	/** Cloth with NumLODs 3x3 geometry-only LODs. */
	TStrongObjectPtr<UChaosClothAsset> MakeAssetBuildCloth(int32 NumLODs)
	{
		EngineTestUtils::FClothGridParams Params;
		Params.NumPerSide = 3;
		Params.bDynamic = false;
		return EngineTestUtils::MakeClothGridAsset(NumLODs, Params);
	}

	int32 GetAssetBuildNumRenderLODs(const UChaosDeformableAssetBase& Asset)
	{
		const FSkeletalMeshRenderData* const RenderData = Asset.GetResourceForRendering();
		return RenderData ? RenderData->LODRenderData.Num() : 0;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetBuildMergedLODCountTest, "ChaosDeformable.Asset.BuildMergedLODCount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetBuildMergedLODCountTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::AssetBuildTests;

	const TStrongObjectPtr<UChaosClothAsset> ClothTwoLODs = MakeAssetBuildCloth(2);
	const TStrongObjectPtr<UChaosClothAsset> ClothOneLOD = MakeAssetBuildCloth(1);
	const TStrongObjectPtr<UFleshAsset> Flesh(NewObject<UFleshAsset>(GetTransientPackage()));
	UTEST_EQUAL(TEXT("Two LOD cloth render LODs"), GetAssetBuildNumRenderLODs(*ClothTwoLODs), 2);
	UTEST_EQUAL(TEXT("One LOD cloth render LODs"), GetAssetBuildNumRenderLODs(*ClothOneLOD), 1);

	const TStrongObjectPtr<UDeformableAsset> Asset(NewObject<UDeformableAsset>(GetTransientPackage()));
	const auto BuildAndCheck = [this, &Asset](const TCHAR* What, const TArray<TObjectPtr<UObject>>& Sources, int32 ExpectedNumLODs)
	{
		Asset->Build(Sources);
		TestEqual(FString::Printf(TEXT("%s: merged LOD count"), What), Asset->GetLODNum(), ExpectedNumLODs);
		TestEqual(FString::Printf(TEXT("%s: LODInfo matches the render data"), What), Asset->GetLODNum(), GetAssetBuildNumRenderLODs(*Asset));
		TestEqual(FString::Printf(TEXT("%s: resolved solver LODs"), What), Asset->GetSolverPropertyCollections().Num(), ExpectedNumLODs);
		TestTrue(FString::Printf(TEXT("%s: every LOD index is valid"), What), Asset->IsValidLODIndex(ExpectedNumLODs - 1));
		TestFalse(FString::Printf(TEXT("%s: no LOD past the count"), What), Asset->IsValidLODIndex(ExpectedNumLODs));
	};

	// Like the outfit merge, the most LODs across the sources; a source with fewer LODs drops out above its last LOD
	AddExpectedMessagePlain(TEXT("has 1 LOD(s); it will not render or simulate at LOD 1 to 1."), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
	BuildAndCheck(TEXT("No sources"), {}, 1);
	BuildAndCheck(TEXT("Two LOD cloth"), { ClothTwoLODs.Get() }, 2);
	BuildAndCheck(TEXT("Two and one LOD cloths"), { ClothTwoLODs.Get(), ClothOneLOD.Get() }, 2);
	BuildAndCheck(TEXT("One and two LOD cloths"), { ClothOneLOD.Get(), ClothTwoLODs.Get() }, 2);
	// Flesh render data is always one LOD
	BuildAndCheck(TEXT("Two LOD cloth and flesh"), { ClothTwoLODs.Get(), Flesh.Get() }, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetBuildSettingsKeyTest, "ChaosDeformable.Asset.BuildSettingsKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetBuildSettingsKeyTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::AssetBuildTests;

	const ITargetPlatform* const Platform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	const TStrongObjectPtr<UChaosClothAsset> Cloth = MakeAssetBuildCloth(1);
	const FString Key = Cloth->BuildDerivedDataKey(Platform);
	TestFalse(TEXT("The asset has a key"), Key.IsEmpty());

	// Catches: assets that keep the data of the old bone influence limit after the project changes it
	// Builds on other threads read the setting, so they have to be done
	FAssetCompilingManager::Get().FinishAllCompilation();
	URendererSettings* const RendererSettings = GetMutableDefault<URendererSettings>();
	{
		const int32 CurrentLimit = RendererSettings->DefaultBoneInfluenceLimit.GetValueForPlatform(*Platform->IniPlatformName());
		const TGuardValue<FPerPlatformInt> Guard(RendererSettings->DefaultBoneInfluenceLimit, FPerPlatformInt(CurrentLimit == 7 ? 6 : 7));
		TestNotEqual(TEXT("The project's bone influence limit is in the key"), Cloth->BuildDerivedDataKey(Platform), Key);
	}
	TestEqual(TEXT("The key is back after the project's setting is"), Cloth->BuildDerivedDataKey(Platform), Key);
	return true;
}

namespace UE::Chaos::Deformable::Private::AssetBuildTests
{
	struct FFleshTransform
	{
		const TCHAR* Name;
		int32 Parent;
		bool bHasGeometry = false;
	};

	/** Flesh-like collection with the given transforms and one transform source per entry of SourceRoots. */
	TUniquePtr<FGeometryCollection> MakeFleshTransformCollection(TConstArrayView<FFleshTransform> Transforms, TConstArrayView<int32> SourceRoots)
	{
		TUniquePtr<FGeometryCollection> Collection = MakeUnique<FGeometryCollection>();
		Collection->AddElements(Transforms.Num(), FGeometryCollection::TransformGroup);
		for (int32 Index = 0; Index < Transforms.Num(); ++Index)
		{
			Collection->BoneName[Index] = Transforms[Index].Name;
			Collection->Parent[Index] = Transforms[Index].Parent;
			Collection->Transform[Index] = FTransform3f(FVector3f(0.f, 0.f, 10.f * Index));
			Collection->TransformToGeometryIndex[Index] = Transforms[Index].bHasGeometry ? 0 : INDEX_NONE;
		}
		GeometryCollection::Facades::FTransformSource TransformSource(*Collection);
		TransformSource.DefineSchema();
		for (int32 SourceIndex = 0; SourceIndex < SourceRoots.Num(); ++SourceIndex)
		{
			TransformSource.AddTransformSource(FString::Printf(TEXT("Skeleton%d"), SourceIndex), FGuid::NewGuid().ToString(), { SourceRoots[SourceIndex] });
		}
		return Collection;
	}

	FString FormatBoneNames(const FReferenceSkeleton& Skeleton)
	{
		TArray<FString> Names;
		for (int32 BoneIndex = 0; BoneIndex < Skeleton.GetRawBoneNum(); ++BoneIndex)
		{
			Names.Add(Skeleton.GetBoneName(BoneIndex).ToString());
		}
		return FString::Join(Names, TEXT(", "));
	}

	FString FormatIndices(TConstArrayView<int32> Indices)
	{
		return FString::JoinBy(Indices, TEXT(", "), [](int32 Index) { return FString::FromInt(Index); });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableAssetFleshPieceSkeletonTest, "ChaosDeformable.Asset.FleshPieceSkeleton",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableAssetFleshPieceSkeletonTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private;
	using namespace UE::Chaos::Deformable::Private::AssetBuildTests;

	// The tetrahedron node's EnforceSingleRoot adds root1 above the skeleton root and the tet geometry
	const FFleshTransform GroupedTransforms[] = { { TEXT("root"), 2 }, { TEXT("spine"), 0 }, { TEXT("root1"), INDEX_NONE }, { TEXT("tets"), 2, true } };
	const FReferenceSkeleton NoFallback;

	// (a) The recorded skeleton is the piece skeleton, root1 and the tets map to its root
	{
		const TUniquePtr<FGeometryCollection> Collection = MakeFleshTransformCollection(GroupedTransforms, { 0 });
		const FFleshPieceSkeleton Skeleton = MakeFleshPieceSkeleton(Collection.Get(), NoFallback, TEXT("Grouped"));
		TestEqual(TEXT("[Grouped] bones"), FormatBoneNames(Skeleton.ReferenceSkeleton), FString(TEXT("root, spine")));
		TestEqual(TEXT("[Grouped] transform bones"), FormatIndices(Skeleton.TransformToBoneIndex), FString(TEXT("0, 1, 0, 0")));
	}

	// (b) Without a transform source every transform without geometry is a bone, as before
	{
		AddExpectedMessagePlain(TEXT("flesh collection bone 'root1' has no parent bone listed before it"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const TUniquePtr<FGeometryCollection> Collection = MakeFleshTransformCollection(GroupedTransforms, {});
		const FFleshPieceSkeleton Skeleton = MakeFleshPieceSkeleton(Collection.Get(), NoFallback, TEXT("NoSource"));
		TestEqual(TEXT("[NoSource] bones"), FormatBoneNames(Skeleton.ReferenceSkeleton), FString(TEXT("root, spine, root1")));
		TestEqual(TEXT("[NoSource] transform bones"), FormatIndices(Skeleton.TransformToBoneIndex), FString(TEXT("0, 1, 2, 2")));
	}

	// (c) Two recorded skeletons under a grouping root are both bones, the second root attaches to the first
	{
		AddExpectedMessagePlain(TEXT("flesh collection bone 'rootB' has no parent bone listed before it"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const FFleshTransform TwoSkeletons[] = { { TEXT("rootA"), 4 }, { TEXT("childA"), 0 }, { TEXT("rootB"), 4 }, { TEXT("childB"), 2 }, { TEXT("group"), INDEX_NONE } };
		const TUniquePtr<FGeometryCollection> Collection = MakeFleshTransformCollection(TwoSkeletons, { 0, 2 });
		const FFleshPieceSkeleton Skeleton = MakeFleshPieceSkeleton(Collection.Get(), NoFallback, TEXT("TwoSkeletons"));
		TestEqual(TEXT("[TwoSkeletons] bones"), FormatBoneNames(Skeleton.ReferenceSkeleton), FString(TEXT("rootA, childA, rootB, childB")));
		TestEqual(TEXT("[TwoSkeletons] transform bones"), FormatIndices(Skeleton.TransformToBoneIndex), FString(TEXT("0, 1, 2, 3, 0")));
		TestEqual(TEXT("[TwoSkeletons] rootB parent"), Skeleton.ReferenceSkeleton.GetParentIndex(2), 0);
	}

	// An out of range recorded root is ignored, leaving the rule without a transform source
	{
		AddExpectedMessagePlain(TEXT("flesh collection bone 'root1' has no parent bone listed before it"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const TUniquePtr<FGeometryCollection> Collection = MakeFleshTransformCollection(GroupedTransforms, { 7 });
		const FFleshPieceSkeleton Skeleton = MakeFleshPieceSkeleton(Collection.Get(), NoFallback, TEXT("BadRoot"));
		TestEqual(TEXT("[BadRoot] bones"), FormatBoneNames(Skeleton.ReferenceSkeleton), FString(TEXT("root, spine, root1")));
	}
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
