// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Level.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "FastGeoComponentCluster.h"
#include "FastGeoContainer.h"
#include "FastGeoSkinnedMeshComponent.h"
#include "Misc/AutomationTest.h"
#include "SkinnedMeshComponentHelper.h"
#include "Tests/AutomationCommon.h"

namespace UE::FastGeo::SkinnedMeshTests
{
	/** Records the scene proxy desc state the mesh object is built from, without building one. */
	class FMeshObjectDescProbe : public FFastGeoSkinnedMeshComponent
	{
	public:
		void Configure(FFastGeoComponentCluster& InCluster, USkinnedAsset& InSkinnedAsset, TConstArrayView<ESkinCacheUsage> InSkinCacheUsage, int32 InStaleMinLODLevel)
		{
			Owner = &InCluster;
			SkinCacheUsage = InSkinCacheUsage;
			FSkinnedMeshSceneProxyDesc& Desc = GetSkinnedMeshSceneProxyDesc();
			Desc.SkinnedAsset = &InSkinnedAsset;
			Desc.MinLODLevel = InStaleMinLODLevel;
		}

		void InitializeSceneProxyDesc()
		{
			InitializeSceneProxyDescDynamicProperties();
		}

		int32 ExpectedMinLODLevel() const
		{
			return FSkinnedMeshComponentHelper::ComputeMinLOD(*this);
		}

		bool bMeshObjectCreated = false;
		TArray<ESkinCacheUsage> SkinCacheUsageAtCreation;
		int32 MinLODLevelAtCreation = INDEX_NONE;

	protected:
		virtual FSkeletalMeshObject* CreateMeshObject() override
		{
			const FSkinnedMeshSceneProxyDesc& Desc = GetSkinnedMeshSceneProxyDesc();
			bMeshObjectCreated = true;
			SkinCacheUsageAtCreation = Desc.SkinCacheUsage;
			MinLODLevelAtCreation = Desc.MinLODLevel;
			return nullptr;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFastGeoSkinnedMeshObjectDescTest, "System.Plugins.FastGeoStreaming.SkinnedMesh.MeshObjectUsesInitializedDesc",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFastGeoSkinnedMeshObjectDescTest::RunTest(const FString& Parameters)
{
	using namespace UE::FastGeo::SkinnedMeshTests;

	USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!TestNotNull(TEXT("The engine skeletal cube loads"), SkeletalMesh))
	{
		return false;
	}

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Editor))
	{
		AddError(TEXT("Failed to create the test world."));
		return false;
	}

	UWorld* World = WorldWrapper.GetTestWorld();
	if (!World->Scene)
	{
		AddInfo(TEXT("Skipped: the test world has no scene."));
		return true;
	}

	UFastGeoContainer* Container = NewObject<UFastGeoContainer>(World->PersistentLevel, NAME_None, RF_Transient);
	FFastGeoComponentCluster Cluster(Container);

	// A cooked component starts with a default desc: its dynamic properties come from the component data.
	const ESkinCacheUsage SkinCacheUsage[] = { ESkinCacheUsage::Disabled };
	const int32 StaleMinLODLevel = 7;
	FMeshObjectDescProbe Component;
	Component.Configure(Cluster, *SkeletalMesh, SkinCacheUsage, StaleMinLODLevel);
	Component.InitializeSceneProxyDesc();

	if (!TestTrue(TEXT("The mesh object is created"), Component.bMeshObjectCreated))
	{
		return false;
	}

	TestEqual(TEXT("The mesh object sees the component skin cache usage"), Component.SkinCacheUsageAtCreation.Num(), 1);
	if (Component.SkinCacheUsageAtCreation.Num() == 1)
	{
		TestTrue(TEXT("The mesh object sees the skin cache disabled"), Component.SkinCacheUsageAtCreation[0] == ESkinCacheUsage::Disabled);
	}

	TestEqual(TEXT("The mesh object sees the min LOD computed for this initialization"), Component.MinLODLevelAtCreation, Component.ExpectedMinLODLevel());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
