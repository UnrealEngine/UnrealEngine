// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/SkinnedAssetCommon.h"
#include "Misc/AutomationTest.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RHIGlobals.h"
#include "SkeletalRenderPublic.h"
#include "SkinningCacheDefinitions.h"
#include "SkinningCacheEligibility.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheInstancedRenderDataTest,
	"System.Renderer.SkinningCache.Eligibility.InstancedRenderData",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheInstancedRenderDataTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	// Fits every case below, independent of the running RHI.
	constexpr uint32 MaxDispatchThreadGroups = 65535;
	TGuardValue<TRHIGlobal<int32>, int32> MaxComputeStorageBuffers(GRHIGlobals.MaxComputeStorageBuffers, SKINNING_CACHE_CLOTH_SKIN_NUM_STORAGE_BUFFERS);

	struct FTestCase
	{
		const TCHAR* Description;
		bool bHasUnifiedBoneMap;
		int32 NumLODs;
		EBoneTransformStorageMode StorageMode;
		bool bExpected;
	};

	const FTestCase TestCases[] =
	{
		{
			TEXT("No LODs with a bone map"),
			false,
			0,
			EBoneTransformStorageMode::BoneMap,
			false
		},
		{
			TEXT("No LODs with a unified bone map"),
			true,
			0,
			EBoneTransformStorageMode::BoneMap,
			false
		},
		{
			TEXT("One non-unified LOD with bone-map storage"),
			false,
			1,
			EBoneTransformStorageMode::BoneMap,
			true
		},
		{
			TEXT("One unified LOD with bone-map storage"),
			true,
			1,
			EBoneTransformStorageMode::BoneMap,
			true
		},
		{
			TEXT("Multiple non-unified LODs with bone-map storage"),
			false,
			2,
			EBoneTransformStorageMode::BoneMap,
			false
		},
		{
			TEXT("Multiple unified LODs with bone-map storage"),
			true,
			2,
			EBoneTransformStorageMode::BoneMap,
			true
		},
		{
			TEXT("No LODs with direct storage"),
			false,
			0,
			EBoneTransformStorageMode::Direct,
			false
		},
		{
			TEXT("No LODs with unified direct storage"),
			true,
			0,
			EBoneTransformStorageMode::Direct,
			false
		},
		{
			TEXT("One non-unified LOD with direct storage"),
			false,
			1,
			EBoneTransformStorageMode::Direct,
			false
		},
		{
			TEXT("One unified LOD with direct storage"),
			true,
			1,
			EBoneTransformStorageMode::Direct,
			false
		},
		{
			TEXT("Multiple non-unified LODs with direct storage"),
			false,
			2,
			EBoneTransformStorageMode::Direct,
			false
		},
		{
			TEXT("Multiple unified LODs with direct storage"),
			true,
			2,
			EBoneTransformStorageMode::Direct,
			false
		},
	};

	const FBoneIndexType RootBoneIndex = 0;
	const FSkelMeshBoneMap UnifiedBoneMap(MakeArrayView(&RootBoneIndex, 1));
	const TArray<FVector3f> Positions = { FVector3f::ZeroVector };
	const bool bNeedsCPUAccess = false;

	for (const FTestCase& TestCase : TestCases)
	{
		FSkeletalMeshRenderData RenderData;
		while (RenderData.LODRenderData.Num() < TestCase.NumLODs)
		{
			FSkeletalMeshLODRenderData* LODData = new FSkeletalMeshLODRenderData();
			LODData->StaticVertexBuffers.PositionVertexBuffer.Init(Positions, bNeedsCPUAccess);

			if (TestCase.bHasUnifiedBoneMap)
			{
				FSkelMeshRenderSection& Section = LODData->RenderSections.AddDefaulted_GetRef();
				Section.BoneMap = UnifiedBoneMap;
				Section.bUnifiedBoneMap = true;
			}

			RenderData.LODRenderData.Add(LODData);
		}

		RenderData.InitUnifiedBoneMapFromLODs();

		const bool bCanServeRenderData = CanServeInstancedRenderData(RenderData, TestCase.StorageMode, MaxDispatchThreadGroups);
		TestEqual(TestCase.Description, bCanServeRenderData, TestCase.bExpected);
	}

	{
		FSkeletalMeshRenderData RenderData;
		RenderData.LODRenderData.Add(new FSkeletalMeshLODRenderData());
		RenderData.InitUnifiedBoneMapFromLODs();

		const bool bCanServeRenderData = CanServeInstancedRenderData(RenderData, EBoneTransformStorageMode::BoneMap, MaxDispatchThreadGroups);
		TestFalse(TEXT("One LOD without vertices with bone-map storage"), bCanServeRenderData);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheRasterLODTest,
	"System.Renderer.SkinningCache.Eligibility.RasterLOD",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheRasterLODTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	const bool bIncluded = true;
	const bool bExcluded = false;
	const ESkinCacheUsage Usages[] = { ESkinCacheUsage::Auto, ESkinCacheUsage::Disabled, ESkinCacheUsage::Enabled };

	for (const ESkinCacheUsage AssetUsage : Usages)
	{
		for (const bool bIsIncludedByDefault : { bIncluded, bExcluded })
		{
			TestTrue(TEXT("Component Enabled wins over the asset and the default"), IsRasterCacheLOD(ESkinCacheUsage::Enabled, AssetUsage, bIsIncludedByDefault));
			TestFalse(TEXT("Component Disabled wins over the asset and the default"), IsRasterCacheLOD(ESkinCacheUsage::Disabled, AssetUsage, bIsIncludedByDefault));
		}
	}

	for (const bool bIsIncludedByDefault : { bIncluded, bExcluded })
	{
		TestTrue(TEXT("Component Auto: asset Enabled wins over the default"), IsRasterCacheLOD(ESkinCacheUsage::Auto, ESkinCacheUsage::Enabled, bIsIncludedByDefault));
		TestFalse(TEXT("Component Auto: asset Disabled wins over the default"), IsRasterCacheLOD(ESkinCacheUsage::Auto, ESkinCacheUsage::Disabled, bIsIncludedByDefault));
	}

	TestTrue(TEXT("Both Auto: inclusive default"), IsRasterCacheLOD(ESkinCacheUsage::Auto, ESkinCacheUsage::Auto, bIncluded));
	TestFalse(TEXT("Both Auto: exclusive default"), IsRasterCacheLOD(ESkinCacheUsage::Auto, ESkinCacheUsage::Auto, bExcluded));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheValidSectionsTest,
	"System.Renderer.SkinningCache.Eligibility.ValidSections",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheValidSectionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	struct FSection
	{
		uint32 NumTriangles;
		bool bDisabled;
	};

	struct FCase
	{
		const TCHAR* Name;
		TArray<FSection> Sections;
		bool bExpected;
	};

	const FCase Cases[] =
	{
		{ TEXT("No sections"),                        {},                                false },
		{ TEXT("Only disabled sections"),             { { 12, true }, { 30, true } },    false },
		{ TEXT("Only sections without triangles"),    { { 0, false } },                  false },
		{ TEXT("A valid section among others"),    { { 12, true }, { 0, false }, { 4, false } }, true },
	};

	for (const FCase& Case : Cases)
	{
		const bool bAddRef = false;
		FSkeletalMeshLODRenderData LODData(bAddRef);
		for (const FSection& Section : Case.Sections)
		{
			FSkelMeshRenderSection& RenderSection = LODData.RenderSections.AddDefaulted_GetRef();
			RenderSection.NumTriangles = Section.NumTriangles;
			RenderSection.bDisabled = Section.bDisabled;
		}

		TestEqual(Case.Name, HasValidSections(LODData), Case.bExpected);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheRenderDataWithoutVerticesTest,
	"System.Renderer.SkinningCache.Eligibility.RenderDataWithoutVertices",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheRenderDataWithoutVerticesTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	FSkeletalMeshRenderData NoLODs;
	TestFalse(TEXT("Render data without LODs"), CanServeRenderData(NoLODs, 65535));

	FSkeletalMeshRenderData EmptyLODs;
	EmptyLODs.LODRenderData.Add(new FSkeletalMeshLODRenderData());
	EmptyLODs.LODRenderData.Add(new FSkeletalMeshLODRenderData());
	TestFalse(TEXT("Render data whose LODs have no vertices"), CanServeRenderData(EmptyLODs, 65535));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheDeviceStorageBuffersTest,
	"System.Renderer.SkinningCache.Eligibility.DeviceStorageBuffers",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheDeviceStorageBuffersTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	const TArray<FVector3f> Positions = { FVector3f::ZeroVector };
	const bool bNeedsCPUAccess = false;

	FSkeletalMeshRenderData SkinnedRenderData;
	FSkeletalMeshLODRenderData* SkinnedLODData = new FSkeletalMeshLODRenderData();
	SkinnedLODData->StaticVertexBuffers.PositionVertexBuffer.Init(Positions, bNeedsCPUAccess);
	SkinnedRenderData.LODRenderData.Add(SkinnedLODData);

	FSkeletalMeshRenderData ClothRenderData;
	FSkeletalMeshLODRenderData* ClothLODData = new FSkeletalMeshLODRenderData();
	ClothLODData->StaticVertexBuffers.PositionVertexBuffer.Init(Positions, bNeedsCPUAccess);
	ClothLODData->RenderSections.AddDefaulted_GetRef().ClothMappingDataLODs.AddDefaulted_GetRef().AddDefaulted();
	ClothRenderData.LODRenderData.Add(ClothLODData);

	struct FTestCase
	{
		const TCHAR* Description;
		int32 MaxComputeStorageBuffers;
		bool bExpectedSkinned;
		bool bExpectedCloth;
	};

	const FTestCase TestCases[] =
	{
		{ TEXT("Fewer storage buffers than the skin pass binds"), SKINNING_CACHE_SKIN_NUM_STORAGE_BUFFERS - 1, false, false },
		{ TEXT("The skin pass's storage buffers"), SKINNING_CACHE_SKIN_NUM_STORAGE_BUFFERS, true, false },
		{ TEXT("The cloth skin pass's storage buffers"), SKINNING_CACHE_CLOTH_SKIN_NUM_STORAGE_BUFFERS, true, true },
	};

	for (const FTestCase& TestCase : TestCases)
	{
		TGuardValue<TRHIGlobal<int32>, int32> MaxComputeStorageBuffers(GRHIGlobals.MaxComputeStorageBuffers, TestCase.MaxComputeStorageBuffers);

		TestEqual(FString::Printf(TEXT("%s: mesh without cloth"), TestCase.Description), CanServeRenderData(SkinnedRenderData, 65535), TestCase.bExpectedSkinned);
		TestEqual(FString::Printf(TEXT("%s: mesh with cloth"), TestCase.Description), CanServeRenderData(ClothRenderData, 65535), TestCase.bExpectedCloth);
	}

	return true;
}

#endif
