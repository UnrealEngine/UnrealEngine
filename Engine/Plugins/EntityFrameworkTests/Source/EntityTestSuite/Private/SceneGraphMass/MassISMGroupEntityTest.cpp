// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "InstancedStaticMeshSceneProxyDesc.h"
#include "ISMPartition/ISMComponentDescriptor.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "MassCommonFragments.h"
#include "MassEngineRenderPoseFragments.h"
#include "MassEngineTypes.h"
#include "MassSignalSubsystem.h"
#include "Materials/Material.h"
#include "Mesh/MassEngineISMGroupUtils.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassRenderStateHelper.h"
#include "Misc/App.h"
#include "SceneGraphTestFixtures.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#define TEST_NAME_ROOT "System.Engine.Mass.MassEngine.ISMGroup"

// UE::MassEngine::Mesh::CreateISMGroupEntity and its move and destroy companions.
// The entry point for a producer that authors a whole instance batch up front (a packed mesh, a baked ISM) instead of one entity per instance.
// The scenarios run on the SceneGraph game-world fixture for its Mass entity manager and world subsystems, and drive the render-state processors directly.
// No SceneGraph entity is involved.
namespace MassISMGroupEntityTests
{

using SceneGraphTestFixtures::CreateProcessorByPath;
using SceneGraphTestFixtures::FSceneGraphGameWorldFixture;
using SceneGraphTestFixtures::LoadCubeMesh;
using SceneGraphTestFixtures::RunProcessor;
using SceneGraphTestFixtures::WorldTestFlags;
using UE::MassEngine::Mesh::CreateISMGroupEntity;
using UE::MassEngine::Mesh::DestroyISMGroupEntity;
using UE::MassEngine::Mesh::FMassISMGroupCreationParams;
using UE::MassEngine::Mesh::SetISMGroupTransform;

static const TCHAR* SetupProcessorClassPath = TEXT("/Script/MassEngine.MassSetupRenderStateProcessor");
static const TCHAR* CreateProcessorClassPath = TEXT("/Script/MassEngine.MassCreateRenderStateProcessor");
static const TCHAR* DirtyUpdateProcessorClassPath = TEXT("/Script/MassEngine.MassRenderStateDirtyUpdateProcessor");

static const FTransform GroupTransform(FQuat::Identity, FVector(1000.0, 0.0, 0.0));
static const FVector InstanceLocations[] =
	{
		FVector(0.0, 0.0, 0.0),
		FVector(200.0, 0.0, 0.0),
		FVector(0.0, 300.0, 0.0),
	};
static constexpr int32 NumInstances = UE_ARRAY_COUNT(InstanceLocations);
static constexpr int32 NumCustomDataFloatsPerInstance = 2;

/** Three instances at the locations above, each with two custom data floats, shadows off so the flags are visibly not the fragment default. */
static FMassISMGroupCreationParams MakeThreeInstanceParams(const TNotNull<UStaticMesh*> Mesh)
{
	FMassISMGroupCreationParams Params;
	Params.StaticMesh = Mesh;
	Params.GroupTransform = GroupTransform;
	TArray<FTransform> InstanceTransforms;
	for (const FVector& Location : InstanceLocations)
	{
		InstanceTransforms.Emplace(FQuat::Identity, Location);
		Params.PerInstanceCustomData.Append({static_cast<float>(Location.X), static_cast<float>(Location.Y)});
	}
	Params.SetInstanceTransforms(InstanceTransforms);
	Params.VisualizationFlags.CastShadow = false;
	return Params;
}

/** True when the world bounds enclose every instance location, placed under the given group transform. */
static bool BoundsEncloseInstances(const FBoxSphereBounds& WorldBounds, const FTransform& Transform)
{
	const FBox Box = WorldBounds.GetBox();
	for (const FVector& Location : InstanceLocations)
	{
		if (!Box.IsInsideOrOn(Transform.TransformPosition(Location)))
		{
			return false;
		}
	}
	return true;
}

} // namespace MassISMGroupEntityTests

//-----------------------------------------------------------------------------
// A synchronous creation lands every authored value in the group's fragments, with the same composition the batching processor builds.
// The group survives the setup and create passes, where an empty group would be destroyed.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassISMGroupEntityCreateTest, TEST_NAME_ROOT ".CreateFillsTheGroupFragments", MassISMGroupEntityTests::WorldTestFlags)
bool FMassISMGroupEntityCreateTest::RunTest(const FString& Parameters)
{
	using namespace MassISMGroupEntityTests;

	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UStaticMesh* Mesh = LoadCubeMesh(*this);
	if (Mesh == nullptr)
	{
		return false;
	}

	const FMassEntityHandle Group = CreateISMGroupEntity(*Fixture.EntityManager, MakeThreeInstanceParams(Mesh));
	UTEST_TRUE(TEXT("The group handle is set"), Group.IsSet());
	UTEST_TRUE(TEXT("Outside Mass processing the group is built synchronously"), Fixture.EntityManager->IsEntityBuilt(Group));

	const FMassEntityView GroupView(*Fixture.EntityManager, Group);
	const FMassRenderISMFragment& RenderISMFragment = GroupView.GetFragmentData<FMassRenderISMFragment>();
	UTEST_EQUAL(TEXT("One slot per authored instance"), RenderISMFragment.PerInstanceSMData.Num(), NumInstances);
	UTEST_EQUAL(TEXT("Every authored instance is live"), RenderISMFragment.NumLiveInstances, NumInstances);
	UTEST_EQUAL(TEXT("The custom data is carried as authored"), RenderISMFragment.PerInstanceSMCustomData.Num(), NumCustomDataFloatsPerInstance * NumInstances);
	UTEST_TRUE(TEXT("The instance slots hold the group-relative transforms"), RenderISMFragment.PerInstanceSMData[1].Transform.GetOrigin().Equals(InstanceLocations[1]));
	UTEST_TRUE(TEXT("The proxy desc points at the mesh"), RenderISMFragment.InstancedStaticMeshSceneProxyDesc->StaticMesh == Mesh);
	UTEST_FALSE(TEXT("Culling is not reversed unless asked"), static_cast<bool>(RenderISMFragment.InstancedStaticMeshSceneProxyDesc->bReverseCulling));
	UTEST_FALSE(TEXT("The visualization flags reach the proxy desc"), static_cast<bool>(RenderISMFragment.InstancedStaticMeshSceneProxyDesc->CastShadow));

	UTEST_TRUE(TEXT("The group transform is the entity transform"), GroupView.GetFragmentData<FTransformFragment>().GetTransform().Equals(GroupTransform));
	UTEST_FALSE(TEXT("The visualization flags are shared as authored"), GroupView.GetConstSharedFragmentData<FMassVisualizationMeshFragment>().CastShadow);
	UTEST_NULL(TEXT("No override materials means the plain group archetype"), GroupView.GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>());
	UTEST_TRUE(TEXT("The group reports bounds enclosing every instance from creation"),
		BoundsEncloseInstances(GroupView.GetFragmentData<FMassRenderPrimitiveFragment>().WorldBounds, GroupTransform));
	UTEST_TRUE(TEXT("The group carries a render-state helper"), GroupView.GetFragmentData<FMassPrimitiveRenderStateFragment>().HasRenderStateHelper());

	UMassProcessor* SetupProcessor = CreateProcessorByPath(*this, Fixture, SetupProcessorClassPath);
	UMassProcessor* CreateProcessor = CreateProcessorByPath(*this, Fixture, CreateProcessorClassPath);
	if (!SetupProcessor || !CreateProcessor)
	{
		return false;
	}
	RunProcessor(Fixture, SetupProcessor);
	RunProcessor(Fixture, CreateProcessor);
	UTEST_TRUE(TEXT("A populated group survives the create pass"), Fixture.EntityManager->IsEntityValid(Group));

	DestroyISMGroupEntity(*Fixture.EntityManager, Group);
	UTEST_FALSE(TEXT("Outside Mass processing the destroy is immediate"), Fixture.EntityManager->IsEntityValid(Group));
	return true;
}

//-----------------------------------------------------------------------------
// A group left with no live instances and no queued destroy, as an external producer can leave it, is destroyed by the create pass.
// Hidden as well, so ShouldCreateRenderState refuses it and the emptiness check has to run ahead of the gate.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassISMGroupEntityEmptyGatedOutTest, TEST_NAME_ROOT ".EmptyGroupIsDestroyedEvenWhenGatedOut", MassISMGroupEntityTests::WorldTestFlags)
bool FMassISMGroupEntityEmptyGatedOutTest::RunTest(const FString& Parameters)
{
	using namespace MassISMGroupEntityTests;

	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UStaticMesh* Mesh = LoadCubeMesh(*this);
	UMassProcessor* SetupProcessor = CreateProcessorByPath(*this, Fixture, SetupProcessorClassPath);
	UMassProcessor* CreateProcessor = CreateProcessorByPath(*this, Fixture, CreateProcessorClassPath);
	if (Mesh == nullptr || !SetupProcessor || !CreateProcessor)
	{
		return false;
	}

	const FMassEntityHandle Group = CreateISMGroupEntity(*Fixture.EntityManager, MakeThreeInstanceParams(Mesh));
	UTEST_TRUE(TEXT("Outside Mass processing the group is built synchronously"), Fixture.EntityManager->IsEntityBuilt(Group));
	FMassEntityView GroupView(*Fixture.EntityManager, Group);
	GroupView.GetFragmentData<FMassRenderPrimitiveFragment>().bIsVisible = false;
	GroupView.GetFragmentData<FMassRenderISMFragment>().NumLiveInstances = 0;

	RunProcessor(Fixture, SetupProcessor);
	RunProcessor(Fixture, CreateProcessor);
	UTEST_FALSE(TEXT("The create pass destroys an empty group the gate refuses"), Fixture.EntityManager->IsEntityValid(Group));
	return true;
}

//-----------------------------------------------------------------------------
// Slot data authored as matrices and authored bounds are taken as they are, and the create pass keeps the authored bounds.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassISMGroupEntityPrebuiltTest, TEST_NAME_ROOT ".AuthoredSlotDataAndBoundsAreTakenAsAuthored", MassISMGroupEntityTests::WorldTestFlags)
bool FMassISMGroupEntityPrebuiltTest::RunTest(const FString& Parameters)
{
	using namespace MassISMGroupEntityTests;

	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UStaticMesh* Mesh = LoadCubeMesh(*this);
	if (Mesh == nullptr)
	{
		return false;
	}

	// Deliberately wider than the cube instances so the authored box is distinguishable from a computed one.
	const FBoxSphereBounds AuthoredLocalBounds(FBox(FVector(-500.0), FVector(1500.0)));
	FMassISMGroupCreationParams Params;
	Params.StaticMesh = Mesh;
	Params.GroupTransform = GroupTransform;
	for (const FVector& Location : InstanceLocations)
	{
		Params.InstanceData.Emplace(FTransform(FQuat::Identity, Location).ToMatrixWithScale());
	}
	Params.LocalBounds = AuthoredLocalBounds;

	const FMassEntityHandle Group = CreateISMGroupEntity(*Fixture.EntityManager, MoveTemp(Params));
	UTEST_TRUE(TEXT("The group is built"), Fixture.EntityManager->IsEntityBuilt(Group));

	const FMassEntityView GroupView(*Fixture.EntityManager, Group);
	const FMassRenderISMFragment& RenderISMFragment = GroupView.GetFragmentData<FMassRenderISMFragment>();
	const FMassRenderPrimitiveFragment& RenderPrimitiveFragment = GroupView.GetFragmentData<FMassRenderPrimitiveFragment>();
	UTEST_EQUAL(TEXT("One slot per authored instance"), RenderISMFragment.PerInstanceSMData.Num(), NumInstances);
	UTEST_EQUAL(TEXT("Every authored instance is live"), RenderISMFragment.NumLiveInstances, NumInstances);
	UTEST_TRUE(TEXT("The slot data is carried as authored"), RenderISMFragment.PerInstanceSMData[2].Transform.GetOrigin().Equals(InstanceLocations[2]));
	UTEST_TRUE(TEXT("The group remembers its bounds are authored"), RenderISMFragment.bBoundsAuthored);
	UTEST_TRUE(TEXT("The local bounds are the authored ones"), RenderPrimitiveFragment.LocalBounds.GetBox().Equals(AuthoredLocalBounds.GetBox()));
	UTEST_TRUE(TEXT("The world bounds are the authored ones under the group transform"),
		RenderPrimitiveFragment.WorldBounds.GetBox().Equals(AuthoredLocalBounds.GetBox().TransformBy(GroupTransform)));

	UMassProcessor* SetupProcessor = CreateProcessorByPath(*this, Fixture, SetupProcessorClassPath);
	UMassProcessor* CreateProcessor = CreateProcessorByPath(*this, Fixture, CreateProcessorClassPath);
	if (!SetupProcessor || !CreateProcessor)
	{
		return false;
	}
	RunProcessor(Fixture, SetupProcessor);
	RunProcessor(Fixture, CreateProcessor);
	// The create pass tags the entity, which moves it to another archetype, so the fragments are read through a fresh view.
	const FMassEntityView CreatedView(*Fixture.EntityManager, Group);
	UTEST_TRUE(TEXT("The create pass keeps the authored local bounds")
		, CreatedView.GetFragmentData<FMassRenderPrimitiveFragment>().LocalBounds.GetBox().Equals(AuthoredLocalBounds.GetBox()));

	DestroyISMGroupEntity(*Fixture.EntityManager, Group);
	return true;
}

//-----------------------------------------------------------------------------
// The render settings of an ISM component descriptor reach the group's proxy desc as they reach the proxy desc of a component built from the same descriptor.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassISMGroupEntityDescriptorTest, TEST_NAME_ROOT ".DescriptorReachesTheProxyDesc", MassISMGroupEntityTests::WorldTestFlags)
bool FMassISMGroupEntityDescriptorTest::RunTest(const FString& Parameters)
{
	using namespace MassISMGroupEntityTests;

	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UStaticMesh* Mesh = LoadCubeMesh(*this);
	if (Mesh == nullptr)
	{
		return false;
	}

	// Every mapped setting moved off its default, so a dropped assignment shows up as a mismatch.
	FISMComponentDescriptor Descriptor;
	Descriptor.StaticMesh = Mesh;
	Descriptor.Mobility = EComponentMobility::Static;
	Descriptor.VirtualTextureRenderPassType = ERuntimeVirtualTextureMainPassType::Never;
	Descriptor.LightmapType = ELightmapType::ForceSurface;
	Descriptor.LightingChannels.bChannel0 = false;
	Descriptor.LightingChannels.bChannel2 = true;
	Descriptor.RayTracingGroupId = 7;
	Descriptor.RayTracingGroupCullingPriority = ERayTracingGroupCullingPriority::CP_0_NEVER_CULL;
	Descriptor.CustomDepthStencilWriteMask = ERendererStencilMask::ERSM_255;
	Descriptor.VirtualTextureCullMips = 3;
	Descriptor.TranslucencySortPriority = 5;
	Descriptor.bOverrideLightMapRes = true;
	Descriptor.OverriddenLightMapRes = 128;
	Descriptor.CustomDepthStencilValue = 42;
	Descriptor.bCastShadow = false;
	Descriptor.bEmissiveLightSource = true;
	Descriptor.bAffectDynamicIndirectLighting = false;
	Descriptor.bAffectDynamicIndirectLightingWhileHidden = true;
	Descriptor.bAffectDistanceFieldLighting = false;
	Descriptor.bCastDynamicShadow = false;
	Descriptor.bCastStaticShadow = false;
	Descriptor.bCastVolumetricTranslucentShadow = true;
	Descriptor.bCastContactShadow = false;
	Descriptor.bSelfShadowOnly = true;
	Descriptor.bCastFarShadow = true;
	Descriptor.bCastInsetShadow = true;
	Descriptor.bCastCinematicShadow = true;
	Descriptor.bCastHiddenShadow = true;
	Descriptor.bCastShadowAsTwoSided = true;
	Descriptor.bReceivesDecals = false;
	Descriptor.bUseAsOccluder = false;
	Descriptor.bRenderCustomDepth = true;
	Descriptor.bRenderInMainPass = false;
	Descriptor.bRenderInDepthPass = false;
	Descriptor.bVisibleInRayTracing = false;
	Descriptor.bVisibleInReflections = false;
	Descriptor.bEvaluateWorldPositionOffset = false;
	Descriptor.WorldPositionOffsetDisableDistance = 1234;
	Descriptor.NanitePixelProgrammableDistance = 56;
	Descriptor.ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Always;
	Descriptor.bReverseCulling = true;
	Descriptor.InstanceMinDrawDistance = 10;
	Descriptor.InstanceStartCullDistance = 100;
	Descriptor.InstanceEndCullDistance = 200;
	Descriptor.InstanceLODDistanceScale = 0.5f;
	Descriptor.bUseGpuLodSelection = false;

	FMassISMGroupCreationParams Params = MakeThreeInstanceParams(Mesh);
	Params.InitializeFromDescriptor(Descriptor);
	const FMassEntityHandle Group = CreateISMGroupEntity(*Fixture.EntityManager, MoveTemp(Params));
	UTEST_TRUE(TEXT("The group is built"), Fixture.EntityManager->IsEntityBuilt(Group));
	const FMassEntityView GroupView(*Fixture.EntityManager, Group);
	const FInstancedStaticMeshSceneProxyDesc& GroupDesc = *GroupView.GetFragmentData<FMassRenderISMFragment>().InstancedStaticMeshSceneProxyDesc;

	// The oracle: the desc a component built from the same descriptor hands its proxy.
	// The component is never registered, so the desc carries no scene-dependent state, which is also what the group desc lacks before its proxy build.
	const UInstancedStaticMeshComponent* Component = Descriptor.CreateComponent(GetTransientPackage());
	const FInstancedStaticMeshSceneProxyDesc ComponentDesc(Component);

#define UTEST_DESC_FIELD(Field) UTEST_TRUE(TEXT(#Field), GroupDesc.Field == ComponentDesc.Field)
#define UTEST_DESC_FLAG(Field) UTEST_TRUE(TEXT(#Field), static_cast<bool>(GroupDesc.Field) == static_cast<bool>(ComponentDesc.Field))
	UTEST_DESC_FIELD(Mobility);
	UTEST_DESC_FIELD(VirtualTextureRenderPassType);
	UTEST_DESC_FIELD(LightmapType);
	UTEST_DESC_FIELD(LightingChannels.bChannel0);
	UTEST_DESC_FIELD(LightingChannels.bChannel1);
	UTEST_DESC_FIELD(LightingChannels.bChannel2);
	UTEST_DESC_FIELD(RayTracingGroupId);
	UTEST_DESC_FIELD(RayTracingGroupCullingPriority);
	UTEST_DESC_FIELD(CustomDepthStencilWriteMask);
	UTEST_DESC_FIELD(VirtualTextureCullMips);
	UTEST_DESC_FIELD(TranslucencySortPriority);
	UTEST_DESC_FIELD(StaticLightMapResolution);
	UTEST_DESC_FIELD(CustomDepthStencilValue);
	UTEST_DESC_FIELD(WorldPositionOffsetDisableDistance);
	UTEST_DESC_FIELD(NanitePixelProgrammableDistance);
	UTEST_DESC_FIELD(ShadowCacheInvalidationBehavior);
	UTEST_DESC_FIELD(InstanceMinDrawDistance);
	UTEST_DESC_FIELD(InstanceStartCullDistance);
	UTEST_DESC_FIELD(InstanceEndCullDistance);
	UTEST_DESC_FIELD(InstanceLODDistanceScale);
	UTEST_DESC_FIELD(bUseGpuLodSelection);
	UTEST_DESC_FLAG(CastShadow);
	UTEST_DESC_FLAG(bEmissiveLightSource);
	UTEST_DESC_FLAG(bAffectDynamicIndirectLighting);
	UTEST_DESC_FLAG(bAffectIndirectLightingWhileHidden);
	UTEST_DESC_FLAG(bAffectDistanceFieldLighting);
	UTEST_DESC_FLAG(bCastDynamicShadow);
	UTEST_DESC_FLAG(bCastStaticShadow);
	UTEST_DESC_FLAG(bCastVolumetricTranslucentShadow);
	UTEST_DESC_FLAG(bCastContactShadow);
	UTEST_DESC_FLAG(bSelfShadowOnly);
	UTEST_DESC_FLAG(bCastFarShadow);
	UTEST_DESC_FLAG(bCastInsetShadow);
	UTEST_DESC_FLAG(bCastCinematicShadow);
	UTEST_DESC_FLAG(bCastHiddenShadow);
	UTEST_DESC_FLAG(bCastShadowAsTwoSided);
	UTEST_DESC_FLAG(bReceivesDecals);
	UTEST_DESC_FLAG(bUseAsOccluder);
	UTEST_DESC_FLAG(bRenderCustomDepth);
	UTEST_DESC_FLAG(bRenderInMainPass);
	UTEST_DESC_FLAG(bRenderInDepthPass);
	UTEST_DESC_FLAG(bVisibleInRayTracing);
	UTEST_DESC_FLAG(bVisibleInReflections);
	UTEST_DESC_FLAG(bEvaluateWorldPositionOffset);
	UTEST_DESC_FLAG(bReverseCulling);
	// FStaticMeshSceneProxyDesc::LightmapType hides the FPrimitiveSceneProxyDesc field FPrimitiveSceneProxy reads, so both are checked.
	UTEST_DESC_FIELD(FPrimitiveSceneProxyDesc::LightmapType);
#undef UTEST_DESC_FLAG
#undef UTEST_DESC_FIELD
	DestroyISMGroupEntity(*Fixture.EntityManager, Group);

	// Without an override the light map resolution is the mesh's, as it is for a component.
	FISMComponentDescriptor MeshResolutionDescriptor = Descriptor;
	MeshResolutionDescriptor.bOverrideLightMapRes = false;
	FMassISMGroupCreationParams MeshResolutionParams = MakeThreeInstanceParams(Mesh);
	MeshResolutionParams.InitializeFromDescriptor(MeshResolutionDescriptor);
	const FMassEntityHandle MeshResolutionGroup = CreateISMGroupEntity(*Fixture.EntityManager, MoveTemp(MeshResolutionParams));
	const FInstancedStaticMeshSceneProxyDesc MeshResolutionComponentDesc(MeshResolutionDescriptor.CreateComponent(GetTransientPackage()));
	UTEST_TRUE(TEXT("The mesh has a light map resolution to fall back to"), MeshResolutionComponentDesc.StaticLightMapResolution > 0);
	UTEST_EQUAL(TEXT("StaticLightMapResolution without an override")
		, FMassEntityView(*Fixture.EntityManager, MeshResolutionGroup).GetFragmentData<FMassRenderISMFragment>().InstancedStaticMeshSceneProxyDesc->StaticLightMapResolution
		, MeshResolutionComponentDesc.StaticLightMapResolution);
	DestroyISMGroupEntity(*Fixture.EntityManager, MeshResolutionGroup);
	return true;
}

//-----------------------------------------------------------------------------
// Every reflected field of FISMComponentDescriptor, base included, and of FMassVisualizationMeshFragment is classified as copied or left out.
// A field added to either struct fails here until it is classified.
// That is the moment to extend the descriptor initializers, InitializeStaticMeshSceneProxyDescFromFragment and the value tests.
//-----------------------------------------------------------------------------
namespace MassISMGroupEntityTests
{

/** Descriptor fields FMassISMGroupCreationParams::InitializeFromDescriptor copies into the visualization fragment or the params. */
static const FName CopiedDescriptorFields[] =
	{
		"Mobility", "VirtualTextureRenderPassType", "LightmapType", "LightingChannels", "RayTracingGroupId", "RayTracingGroupCullingPriority",
		"CustomDepthStencilWriteMask", "VirtualTextureCullMips", "TranslucencySortPriority", "bOverrideLightMapRes", "OverriddenLightMapRes",
		"CustomDepthStencilValue", "WorldPositionOffsetDisableDistance", "NanitePixelProgrammableDistance", "ShadowCacheInvalidationBehavior",
		"bCastShadow", "bEmissiveLightSource", "bAffectDynamicIndirectLighting", "bAffectDynamicIndirectLightingWhileHidden", "bAffectDistanceFieldLighting",
		"bCastDynamicShadow", "bCastStaticShadow", "bCastVolumetricTranslucentShadow", "bCastContactShadow", "bSelfShadowOnly", "bCastFarShadow",
		"bCastInsetShadow", "bCastCinematicShadow", "bCastHiddenShadow", "bCastShadowAsTwoSided", "bReceivesDecals", "bUseAsOccluder", "bRenderCustomDepth",
		"bHiddenInGame", "bRenderInMainPass", "bRenderInDepthPass", "bVisibleInRayTracing", "bVisibleInReflections", "bEvaluateWorldPositionOffset",
		"bReverseCulling", "InstanceMinDrawDistance", "InstanceStartCullDistance", "InstanceEndCullDistance", "InstanceLODDistanceScale", "bUseGpuLodSelection",
		"DetailMode",
	};

/**
 * Descriptor fields that describe the component object, its collision, its navigation export or editor-only behavior rather than its render settings.
 * The collision and navigation ones belong to the physics and navigation fragments a producer adds separately.
 */
static const FName IgnoredDescriptorFields[] =
	{
		"Hash", "ComponentClass", "BodyInstance", "bUseDefaultCollision", "bGenerateOverlapEvents",
		"bHasCustomNavigableGeometry", "bOverrideNavigationExport", "bForceNavigationObstacle", "bOverrideNavAreaClass", "NavAreaClass",
		"bCanEverAffectNavigation", "bFillCollisionUnderneathForNavmesh", "bRasterizeAsFilledConvexVolume",
		"bEnableDensityScaling", "bEnableDiscardOnLoad", "bVisible", "bIsEditorOnly", "bSelectable", "bHasPerInstanceHitProxies",
#if WITH_EDITORONLY_DATA
		"HLODBatchingPolicy", "bIncludeInHLOD", "bConsiderForActorPlacementWhenHidden",
#endif // WITH_EDITORONLY_DATA
	};

/** Fields FISMComponentDescriptor adds to its base, which FMassISMGroupCreationParams::InitializeFromDescriptorWithAssets copies. */
static const FName CopiedAssetDescriptorFields[] =
	{
		"StaticMesh", "OverrideMaterials", "OverlayMaterial", "RuntimeVirtualTextures",
	};

/**
 * Fields FISMComponentDescriptor adds to its base that the caller handles.
 * The caller composes LocalTransform into GroupTransform, and StaticMeshComponent is the descriptor's source.
 */
static const FName IgnoredAssetDescriptorFields[] =
	{
		"LocalTransform", "StaticMeshComponent",
	};

/**
 * Fragment fields InitializeStaticMeshSceneProxyDescFromFragment forwards to the proxy desc.
 * DescriptorReachesTheProxyDesc asserts each by value, except HiddenInGame, NeverDistanceCull and MaxDrawDistance,
 * and CollisionEnabled, which the descriptor does not set: MeshVisibilityFlagsTest.cpp asserts its mapping.
 */
static const FName ForwardedFragmentFields[] =
	{
		"CustomDepthStencilValue", "TranslucencySortPriority", "LightingChannels", "Mobility", "LightmapType", "VirtualTextureRenderPassType",
		"RayTracingGroupCullingPriority", "CustomDepthStencilWriteMask", "ShadowCacheInvalidationBehavior", "RayTracingGroupId", "VirtualTextureCullMips",
		"StaticLightMapResolution", "WorldPositionOffsetDisableDistance", "NanitePixelProgrammableDistance", "MaxDrawDistance",
		"HiddenInGame", "CastShadow", "CastShadowAsTwoSided", "CastHiddenShadow", "AffectDynamicIndirectLighting", "AffectIndirectLightingWhileHidden",
		"ReceivesDecals", "NeverDistanceCull", "CastFarShadow", "CastInsetShadow", "CastContactShadow", "RenderCustomDepth", "VisibleInReflections",
		"VisibleInRayTracing", "EmissiveLightSource", "AffectDistanceFieldLighting", "CastDynamicShadow", "CastStaticShadow", "CastVolumetricTranslucentShadow",
		"SelfShadowOnly", "CastCinematicShadow", "UseAsOccluder", "RenderInMainPass", "RenderInDepthPass", "EvaluateWorldPositionOffset",
		"CollisionEnabled",
	};

/**
 * Fragment fields the render-state helper reads itself when it builds the desc's dynamic properties, rather than the fragment mapping.
 * The ISM component descriptor does not carry them.
 */
static const FName HelperReadFragmentFields[] =
	{
		"MeshDrawCommandStatsCategory",
	};

/** What to do about an unclassified FISMComponentDescriptor field, printed with the failure. */
static const TCHAR* const DescriptorFieldFixHint =
	TEXT("If the group should honor it, copy it in FMassISMGroupCreationParams::InitializeFromDescriptor (InitializeFromDescriptorWithAssets for an asset field),")
	TEXT(" add it to CopiedDescriptorFields (CopiedAssetDescriptorFields) and assert its value where it lands:")
	TEXT(" DescriptorReachesTheProxyDesc for the proxy desc, MassISMGroupEntityInputsTest.cpp for a fragment or an asset field.")
	TEXT(" Otherwise add it to IgnoredDescriptorFields (IgnoredAssetDescriptorFields).");

/** What to do about an unclassified FMassVisualizationMeshFragment field, printed with the failure. */
static const TCHAR* const FragmentFieldFixHint =
	TEXT("Forward it to the proxy desc in UE::MassEngine::Mesh::InitializeStaticMeshSceneProxyDescFromFragment,")
	TEXT(" add it to ForwardedFragmentFields and assert it in DescriptorReachesTheProxyDesc.")
	TEXT(" If the render-state helper reads it itself instead, add it to HelperReadFragmentFields.");

/**
 * Every reflected field of Struct appears in exactly one list, and every listed name is a field of Struct.
 * FixHint tells whoever added a field what to change, since a CI failure shows the error and not this file.
 */
static bool CheckStructFieldsAreClassified(FAutomationTestBase& Test, const UScriptStruct& Struct, TConstArrayView<TConstArrayView<FName>> Lists, const TCHAR* FixHint)
{
	static const TCHAR* const TestFile = TEXT("MassISMGroupEntityTest.cpp (EntityTestSuite)");

	bool bPassed = true;
	TSet<FName> ListedNames;
	for (const TConstArrayView<FName>& List : Lists)
	{
		for (const FName& Name : List)
		{
			bool bAlreadyListed = false;
			ListedNames.Add(Name, &bAlreadyListed);
			if (bAlreadyListed)
			{
				Test.AddError(FString::Printf(TEXT("%s::%s is listed twice in %s, keep one entry"), *Struct.GetName(), *Name.ToString(), TestFile));
				bPassed = false;
			}
			if (Struct.FindPropertyByName(Name) == nullptr)
			{
				Test.AddError(FString::Printf(TEXT("%s::%s is listed in %s but is not a reflected field: rename or drop the entry, and the matching copy and assertion if any")
					, *Struct.GetName(), *Name.ToString(), TestFile));
				bPassed = false;
			}
		}
	}
	for (TFieldIterator<FProperty> It(&Struct); It; ++It)
	{
		if (!ListedNames.Contains(It->GetFName()))
		{
			Test.AddError(FString::Printf(TEXT("%s::%s is not classified in %s. %s")
				, *It->GetOwnerStruct()->GetName(), *It->GetName(), TestFile, FixHint));
			bPassed = false;
		}
	}
	return bPassed;
}

} // namespace MassISMGroupEntityTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassISMGroupEntityFieldParityTest, TEST_NAME_ROOT ".EveryDescriptorAndFragmentFieldIsClassified", MassISMGroupEntityTests::WorldTestFlags)
bool FMassISMGroupEntityFieldParityTest::RunTest(const FString& Parameters)
{
	using namespace MassISMGroupEntityTests;

	// FISMComponentDescriptor's reflected fields include its base's, so the base lists take part in its check.
	bool bPassed = CheckStructFieldsAreClassified(*this, *FISMComponentDescriptor::StaticStruct()
		, {CopiedDescriptorFields, IgnoredDescriptorFields, CopiedAssetDescriptorFields, IgnoredAssetDescriptorFields}, DescriptorFieldFixHint);
	bPassed &= CheckStructFieldsAreClassified(*this, *FMassVisualizationMeshFragment::StaticStruct()
		, {ForwardedFragmentFields, HelperReadFragmentFields}, FragmentFieldFixHint);
	return bPassed;
}

//-----------------------------------------------------------------------------
// Groups created with equal settings share one chunk: the shared fragment values are keyed by value, not by the params instance they came from.
// A group with other settings opens its own chunk.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassISMGroupEntityChunkSharingTest, TEST_NAME_ROOT ".GroupsWithEqualSettingsShareAChunk", MassISMGroupEntityTests::WorldTestFlags)
bool FMassISMGroupEntityChunkSharingTest::RunTest(const FString& Parameters)
{
	using namespace MassISMGroupEntityTests;
	using SceneGraphTestFixtures::DoEntitiesShareAChunk;

	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UStaticMesh* Mesh = LoadCubeMesh(*this);
	if (Mesh == nullptr)
	{
		return false;
	}

	const FMassEntityHandle FirstGroup = CreateISMGroupEntity(*Fixture.EntityManager, MakeThreeInstanceParams(Mesh));
	const FMassEntityHandle SecondGroup = CreateISMGroupEntity(*Fixture.EntityManager, MakeThreeInstanceParams(Mesh));
	FMassISMGroupCreationParams OtherParams = MakeThreeInstanceParams(Mesh);
	OtherParams.VisualizationFlags.CastShadow = !OtherParams.VisualizationFlags.CastShadow;
	const FMassEntityHandle OtherGroup = CreateISMGroupEntity(*Fixture.EntityManager, MoveTemp(OtherParams));
	UTEST_TRUE(TEXT("All three groups are built")
		, Fixture.EntityManager->IsEntityBuilt(FirstGroup) && Fixture.EntityManager->IsEntityBuilt(SecondGroup) && Fixture.EntityManager->IsEntityBuilt(OtherGroup));

	const FMassEntityView FirstView(*Fixture.EntityManager, FirstGroup);
	const FMassEntityView SecondView(*Fixture.EntityManager, SecondGroup);
	UTEST_EQUAL(TEXT("Equal settings resolve to one shared fragment instance")
		, &FirstView.GetConstSharedFragmentData<FMassVisualizationMeshFragment>(), &SecondView.GetConstSharedFragmentData<FMassVisualizationMeshFragment>());
	UTEST_TRUE(TEXT("Groups with equal settings share a chunk"), DoEntitiesShareAChunk(*Fixture.EntityManager, FirstGroup, SecondGroup));
	UTEST_FALSE(TEXT("A group with other settings sits in another chunk"), DoEntitiesShareAChunk(*Fixture.EntityManager, FirstGroup, OtherGroup));

	DestroyISMGroupEntity(*Fixture.EntityManager, FirstGroup);
	DestroyISMGroupEntity(*Fixture.EntityManager, SecondGroup);
	DestroyISMGroupEntity(*Fixture.EntityManager, OtherGroup);
	return true;
}

//-----------------------------------------------------------------------------
// Override materials select the archetype variant carrying FMassOverrideMaterialsFragment, slot-aligned as authored, and reverse culling reaches the desc.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassISMGroupEntityOverrideMaterialsTest, TEST_NAME_ROOT ".OverrideMaterialsAndReverseCulling", MassISMGroupEntityTests::WorldTestFlags)
bool FMassISMGroupEntityOverrideMaterialsTest::RunTest(const FString& Parameters)
{
	using namespace MassISMGroupEntityTests;

	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UStaticMesh* Mesh = LoadCubeMesh(*this);
	if (Mesh == nullptr)
	{
		return false;
	}

	UMaterial* OverrideMaterial = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	FMassISMGroupCreationParams Params = MakeThreeInstanceParams(Mesh);
	Params.OverrideMaterials.Add(OverrideMaterial);
	Params.bReverseCulling = true;

	const FMassEntityHandle Group = CreateISMGroupEntity(*Fixture.EntityManager, MoveTemp(Params));
	UTEST_TRUE(TEXT("The group is built"), Fixture.EntityManager->IsEntityBuilt(Group));

	const FMassEntityView GroupView(*Fixture.EntityManager, Group);
	const FMassOverrideMaterialsFragment* OverrideMaterialsFragment = GroupView.GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>();
	UTEST_NOT_NULL(TEXT("Override materials select the overrides archetype"), OverrideMaterialsFragment);
	UTEST_EQUAL(TEXT("The override slots are carried as authored"), OverrideMaterialsFragment->OverrideMaterials.Num(), 1);
	UTEST_TRUE(TEXT("Slot 0 holds the override"), OverrideMaterialsFragment->OverrideMaterials[0].Get() == OverrideMaterial);
	UTEST_TRUE(TEXT("Reverse culling reaches the proxy desc"),
		static_cast<bool>(GroupView.GetFragmentData<FMassRenderISMFragment>().InstancedStaticMeshSceneProxyDesc->bReverseCulling));

	DestroyISMGroupEntity(*Fixture.EntityManager, Group);
	return true;
}

//-----------------------------------------------------------------------------
// A group move writes the transform and raises TransformChanged.
// The render-state dirty pass then rebuilds the bounds around the moved instances.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassISMGroupEntityMoveTest, TEST_NAME_ROOT ".MoveRefreshesTheBoundsThroughTheDirtyPass", MassISMGroupEntityTests::WorldTestFlags)
bool FMassISMGroupEntityMoveTest::RunTest(const FString& Parameters)
{
	using namespace MassISMGroupEntityTests;

	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UStaticMesh* Mesh = LoadCubeMesh(*this);
	if (Mesh == nullptr)
	{
		return false;
	}

	// The dirty pass subscribes to its signals during initialization, so it must exist before the move raises them.
	// It is outered to the test world so its initialization can reach the signal subsystem.
	UClass* DirtyUpdateProcessorClass = FindObject<UClass>(nullptr, DirtyUpdateProcessorClassPath);
	UTEST_NOT_NULL(TEXT("The render-state dirty update processor class is found"), DirtyUpdateProcessorClass);
	UMassProcessor* DirtyUpdateProcessor = NewObject<UMassProcessor>(Fixture.WorldWrapper.GetTestWorld(), DirtyUpdateProcessorClass, NAME_None, RF_Transient);
	DirtyUpdateProcessor->CallInitialize(Fixture.WorldWrapper.GetTestWorld(), Fixture.EntityManager->AsShared());

	const FMassEntityHandle Group = CreateISMGroupEntity(*Fixture.EntityManager, MakeThreeInstanceParams(Mesh));
	UTEST_TRUE(TEXT("The group is built"), Fixture.EntityManager->IsEntityBuilt(Group));

	const FTransform MovedTransform(FQuat::Identity, GroupTransform.GetLocation() + FVector(0.0, 0.0, 5000.0));
	UTEST_TRUE(TEXT("Moving a built group succeeds"), SetISMGroupTransform(*Fixture.EntityManager, Group, MovedTransform));
	{
		const FMassEntityView GroupView(*Fixture.EntityManager, Group);
		UTEST_TRUE(TEXT("The transform is written right away"), GroupView.GetFragmentData<FTransformFragment>().GetTransform().Equals(MovedTransform));
		UTEST_FALSE(TEXT("The bounds wait for the dirty pass"), BoundsEncloseInstances(GroupView.GetFragmentData<FMassRenderPrimitiveFragment>().WorldBounds, MovedTransform));
	}

	RunProcessor(Fixture, DirtyUpdateProcessor);
	{
		const FMassEntityView GroupView(*Fixture.EntityManager, Group);
		UTEST_TRUE(TEXT("The dirty pass rebuilds the bounds around the moved instances"),
			BoundsEncloseInstances(GroupView.GetFragmentData<FMassRenderPrimitiveFragment>().WorldBounds, MovedTransform));
	}

	DestroyISMGroupEntity(*Fixture.EntityManager, Group);
	UTEST_FALSE(TEXT("Moving a destroyed group reports failure instead of writing"), SetISMGroupTransform(*Fixture.EntityManager, Group, GroupTransform));
	return true;
}

//-----------------------------------------------------------------------------
// A group that carries a render offset is rendered away from its simulated transform.
// Its world bounds follow the render pose, from the create pass and from the dirty pass after an offset change.
// Both passes do so for computed bounds and for authored ones.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassISMGroupEntityRenderOffsetTest, TEST_NAME_ROOT ".RenderOffsetMovesTheBounds", MassISMGroupEntityTests::WorldTestFlags)
bool FMassISMGroupEntityRenderOffsetTest::RunTest(const FString& Parameters)
{
	using namespace MassISMGroupEntityTests;

	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UStaticMesh* Mesh = LoadCubeMesh(*this);
	if (Mesh == nullptr)
	{
		return false;
	}
	UMassSignalSubsystem* SignalSubsystem = Fixture.WorldWrapper.GetTestWorld()->GetSubsystem<UMassSignalSubsystem>();
	UTEST_NOT_NULL(TEXT("The test world has a Mass signal subsystem"), SignalSubsystem);

	// The dirty pass subscribes to its signals during initialization, so it must exist before the offset change raises them.
	// It is outered to the test world so its initialization can reach the signal subsystem.
	UMassProcessor* DirtyUpdateProcessor = CreateProcessorByPath(*this, Fixture, DirtyUpdateProcessorClassPath, Fixture.WorldWrapper.GetTestWorld());
	UMassProcessor* SetupProcessor = CreateProcessorByPath(*this, Fixture, SetupProcessorClassPath);
	UMassProcessor* CreateProcessor = CreateProcessorByPath(*this, Fixture, CreateProcessorClassPath);
	if (!DirtyUpdateProcessor || !SetupProcessor || !CreateProcessor)
	{
		return false;
	}

	FMassEntityManager& EntityManager = *Fixture.EntityManager;
	const FMassEntityHandle Group = CreateISMGroupEntity(EntityManager, MakeThreeInstanceParams(Mesh));
	UTEST_TRUE(TEXT("The group is built"), EntityManager.IsEntityBuilt(Group));

	const FBoxSphereBounds AuthoredLocalBounds(FBox(FVector(-500.0), FVector(1500.0)));
	FMassISMGroupCreationParams AuthoredParams = MakeThreeInstanceParams(Mesh);
	AuthoredParams.LocalBounds = AuthoredLocalBounds;
	const FMassEntityHandle AuthoredGroup = CreateISMGroupEntity(EntityManager, MoveTemp(AuthoredParams));
	UTEST_TRUE(TEXT("The group with authored bounds is built"), EntityManager.IsEntityBuilt(AuthoredGroup));

	// Far enough that bounds at one pose enclose no instance of the other.
	const FVector CreateOffset(0.0, 0.0, 5000.0);
	const FTransform CreateRenderTransform(FQuat::Identity, GroupTransform.GetLocation() + CreateOffset);
	for (const FMassEntityHandle OffsetGroup : {Group, AuthoredGroup})
	{
		EntityManager.AddFragmentToEntity(OffsetGroup, FMassRenderOffsetFragment::StaticStruct());
		EntityManager.GetFragmentDataChecked<FMassRenderOffsetFragment>(OffsetGroup).Translation = CreateOffset;
	}

	RunProcessor(Fixture, SetupProcessor);
	RunProcessor(Fixture, CreateProcessor);
	UTEST_TRUE(TEXT("The group survives the create pass"), EntityManager.IsEntityValid(Group));
	// The create pass rebuilds the bounds only when it builds a render state, which a process that never renders refuses.
	if (FApp::CanEverRender())
	{
		const FMassEntityView GroupView(EntityManager, Group);
		UTEST_TRUE(TEXT("The create pass builds the bounds around the instances at the render pose"),
			BoundsEncloseInstances(GroupView.GetFragmentData<FMassRenderPrimitiveFragment>().WorldBounds, CreateRenderTransform));
		const FMassEntityView AuthoredGroupView(EntityManager, AuthoredGroup);
		UTEST_TRUE(TEXT("The create pass places authored bounds at the render pose"),
			AuthoredGroupView.GetFragmentData<FMassRenderPrimitiveFragment>().WorldBounds.GetBox().Equals(AuthoredLocalBounds.GetBox().TransformBy(CreateRenderTransform)));
	}
	else
	{
		AddInfo(TEXT("The process never renders, so the create pass builds no render state and its bounds are not checked"));
	}

	const FVector MovedOffset(0.0, 9000.0, 0.0);
	const FTransform MovedRenderTransform(FQuat::Identity, GroupTransform.GetLocation() + MovedOffset);
	for (const FMassEntityHandle MovedGroup : {Group, AuthoredGroup})
	{
		EntityManager.GetFragmentDataChecked<FMassRenderOffsetFragment>(MovedGroup).Translation = MovedOffset;
		SignalSubsystem->SignalEntity(UE::Mass::Signals::RenderTransformChanged, MovedGroup);
	}
	RunProcessor(Fixture, DirtyUpdateProcessor);
	{
		const FMassEntityView GroupView(EntityManager, Group);
		UTEST_TRUE(TEXT("The simulated transform is left as authored"), GroupView.GetFragmentData<FTransformFragment>().GetTransform().Equals(GroupTransform));
		UTEST_TRUE(TEXT("The dirty pass moves the bounds to the new render pose"),
			BoundsEncloseInstances(GroupView.GetFragmentData<FMassRenderPrimitiveFragment>().WorldBounds, MovedRenderTransform));
		const FMassRenderPrimitiveFragment& AuthoredPrimitiveFragment = FMassEntityView(EntityManager, AuthoredGroup).GetFragmentData<FMassRenderPrimitiveFragment>();
		UTEST_TRUE(TEXT("The dirty pass keeps the authored local bounds"), AuthoredPrimitiveFragment.LocalBounds.GetBox().Equals(AuthoredLocalBounds.GetBox()));
		UTEST_TRUE(TEXT("The dirty pass moves authored bounds to the new render pose"),
			AuthoredPrimitiveFragment.WorldBounds.GetBox().Equals(AuthoredLocalBounds.GetBox().TransformBy(MovedRenderTransform)));
	}

	DestroyISMGroupEntity(EntityManager, Group);
	DestroyISMGroupEntity(EntityManager, AuthoredGroup);
	return true;
}

//-----------------------------------------------------------------------------
// Inside Mass processing the handle is reserved immediately and the build waits for the command flush, as do a move and the destroy.
// A move issued before the build lands on the built group at the same flush instead of being lost.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassISMGroupEntityDeferredTest, TEST_NAME_ROOT ".CreateAndDestroyDeferWhileProcessing", MassISMGroupEntityTests::WorldTestFlags)
bool FMassISMGroupEntityDeferredTest::RunTest(const FString& Parameters)
{
	using namespace MassISMGroupEntityTests;

	const UE::Mass::Test::FInProgressTestScope TestScope;
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UStaticMesh* Mesh = LoadCubeMesh(*this);
	if (Mesh == nullptr)
	{
		return false;
	}

	// Observations are asserted after the scope closes, so a failure never returns with the processing scope open and the build unflushed.
	const FTransform MovedTransform(FQuat::Identity, GroupTransform.GetLocation() + FVector(0.0, 0.0, 5000.0));
	FMassEntityHandle Group;
	bool bBuiltWhileProcessing = true;
	bool bMoveAccepted = false;
	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		Group = CreateISMGroupEntity(*Fixture.EntityManager, MakeThreeInstanceParams(Mesh));
		bBuiltWhileProcessing = Group.IsSet() && Fixture.EntityManager->IsEntityBuilt(Group);
		bMoveAccepted = SetISMGroupTransform(*Fixture.EntityManager, Group, MovedTransform);
	}
	Fixture.EntityManager->FlushCommands();
	UTEST_TRUE(TEXT("The handle is reserved while processing"), Group.IsSet());
	UTEST_FALSE(TEXT("The build waits for the flush"), bBuiltWhileProcessing);
	UTEST_TRUE(TEXT("A move on the pending group is accepted"), bMoveAccepted);
	UTEST_TRUE(TEXT("The flush builds the group"), Fixture.EntityManager->IsEntityBuilt(Group));
	{
		const FMassEntityView GroupView(*Fixture.EntityManager, Group);
		UTEST_EQUAL(TEXT("The deferred build carries every instance"), GroupView.GetFragmentData<FMassRenderISMFragment>().NumLiveInstances, NumInstances);
		UTEST_TRUE(TEXT("The move queued before the build lands on the built group"), GroupView.GetFragmentData<FTransformFragment>().GetTransform().Equals(MovedTransform));
	}

	bool bValidAfterDeferredDestroy = false;
	{
		const FMassEntityManager::FScopedProcessing ProcessingScope = Fixture.EntityManager->NewProcessingScope();
		DestroyISMGroupEntity(*Fixture.EntityManager, Group);
		bValidAfterDeferredDestroy = Fixture.EntityManager->IsEntityValid(Group);
	}
	Fixture.EntityManager->FlushCommands();
	UTEST_TRUE(TEXT("The destroy waits for the flush"), bValidAfterDeferredDestroy);
	UTEST_FALSE(TEXT("The flush destroys the group"), Fixture.EntityManager->IsEntityValid(Group));
	return true;
}

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
