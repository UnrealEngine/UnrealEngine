// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/StaticMesh.h"
#include "InstancedStaticMeshSceneProxyDesc.h"
#include "ISMPartition/ISMComponentDescriptor.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Mesh/MassEngineISMGroupUtils.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassEngineMeshUtils.h"
#include "Mesh/MassPrimitiveRenderStateHelper.h"
#include "Mesh/MassRenderStateHelper.h"
#include "Misc/App.h"
#include "SceneGraphTestFixtures.h"
#include "StaticMeshCompiler.h"
#include "UObject/Package.h"
#include "VT/RuntimeVirtualTexture.h"

#define TEST_NAME_ROOT "System.Engine.Mass.MassEngine.ISMGroup.Inputs"

// The per-group inputs of UE::MassEngine::Mesh::FMassISMGroupCreationParams other than the instances and the render settings.
// Each test reads the fragments of the built group, so a dropped assignment shows up as a default value.
namespace MassISMGroupEntityInputsTests
{

using SceneGraphTestFixtures::CreateProcessorByPath;
using SceneGraphTestFixtures::FSceneGraphGameWorldFixture;
using SceneGraphTestFixtures::LoadCubeMesh;
using SceneGraphTestFixtures::RunProcessor;
using SceneGraphTestFixtures::WorldTestFlags;
using UE::MassEngine::Mesh::BuildInstanceRandomIDs;
using UE::MassEngine::Mesh::CreateISMGroupEntity;
using UE::MassEngine::Mesh::DestroyISMGroupEntity;
using UE::MassEngine::Mesh::FMassISMGroupCreationParams;

static const TCHAR* SetupProcessorClassPath = TEXT("/Script/MassEngine.MassSetupRenderStateProcessor");
static const TCHAR* CreateProcessorClassPath = TEXT("/Script/MassEngine.MassCreateRenderStateProcessor");

static const FVector InstanceLocations[] =
	{
		FVector(0.0, 0.0, 0.0),
		FVector(200.0, 0.0, 0.0),
		FVector(0.0, 300.0, 0.0),
	};

static FMassISMGroupCreationParams MakeThreeInstanceParams(const TNotNull<UStaticMesh*> Mesh)
{
	FMassISMGroupCreationParams Params;
	Params.StaticMesh = Mesh;
	TArray<FTransform> InstanceTransforms;
	for (const FVector& Location : InstanceLocations)
	{
		InstanceTransforms.Emplace(FQuat::Identity, Location);
	}
	Params.SetInstanceTransforms(InstanceTransforms);
	return Params;
}

} // namespace MassISMGroupEntityInputsTests

//-----------------------------------------------------------------------------
// The overlay material lands in the override materials fragment and the proxy desc.
// The virtual textures and the detail mode land on the render primitive fragment.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassISMGroupEntityOverlayTest, TEST_NAME_ROOT ".OverlayVirtualTexturesAndDetailMode", MassISMGroupEntityInputsTests::WorldTestFlags)
bool FMassISMGroupEntityOverlayTest::RunTest(const FString& Parameters)
{
	using namespace MassISMGroupEntityInputsTests;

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
#if WITH_EDITOR
	// The create pass builds no proxy for a mesh that is still compiling.
	FStaticMeshCompilingManager::Get().FinishAllCompilation();
#endif // WITH_EDITOR

	UMaterial* OverlayMaterial = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	URuntimeVirtualTexture* RuntimeVirtualTexture = NewObject<URuntimeVirtualTexture>(GetTransientPackage(), NAME_None, RF_Transient);
	FMassISMGroupCreationParams Params = MakeThreeInstanceParams(Mesh);
	Params.OverlayMaterial = OverlayMaterial;
	Params.RuntimeVirtualTextures.Add(RuntimeVirtualTexture);
	Params.DetailMode = DM_High;

	// A transient material carries no usage flags, so the overlay is reported as unable to draw on instances.
	AddExpectedMessage(TEXT("Overlay material"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FMassEntityHandle Group = CreateISMGroupEntity(*Fixture.EntityManager, MoveTemp(Params));
	UTEST_TRUE(TEXT("The group is built"), Fixture.EntityManager->IsEntityBuilt(Group));

	const FMassEntityView GroupView(*Fixture.EntityManager, Group);
	const FMassOverrideMaterialsFragment* OverrideMaterialsFragment = GroupView.GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>();
	UTEST_NOT_NULL(TEXT("An overlay alone selects the override materials archetype"), OverrideMaterialsFragment);
	UTEST_TRUE(TEXT("The overlay material is held by the override materials fragment"), OverrideMaterialsFragment->OverlayMaterial.Get() == OverlayMaterial);
	const FMassRenderPrimitiveFragment& RenderPrimitiveFragment = GroupView.GetFragmentData<FMassRenderPrimitiveFragment>();
	UTEST_EQUAL(TEXT("One virtual texture is carried"), RenderPrimitiveFragment.RuntimeVirtualTextures.Num(), 1);
	UTEST_TRUE(TEXT("The virtual texture is the authored one"), RenderPrimitiveFragment.RuntimeVirtualTextures[0] == RuntimeVirtualTexture);
	UTEST_TRUE(TEXT("The detail mode reaches the render primitive fragment"), RenderPrimitiveFragment.DetailMode == DM_High);

	UMassProcessor* SetupProcessor = CreateProcessorByPath(*this, Fixture, SetupProcessorClassPath);
	UMassProcessor* CreateProcessor = CreateProcessorByPath(*this, Fixture, CreateProcessorClassPath);
	if (!SetupProcessor || !CreateProcessor)
	{
		return false;
	}
	RunProcessor(Fixture, SetupProcessor);
	RunProcessor(Fixture, CreateProcessor);
	if (FApp::CanEverRender())
	{
		const FMassEntityView BuiltGroupView(*Fixture.EntityManager, Group);
		FMassPrimitiveRenderStateFragment& RenderStateFragment = BuiltGroupView.GetFragmentData<FMassPrimitiveRenderStateFragment>();
		FMassPrimitiveRenderStateHelper& RenderStateHelper = RenderStateFragment.GetRenderStateHelper<FMassPrimitiveRenderStateHelper>();
		UTEST_TRUE(TEXT("The create pass builds the proxy, which needs r.DetailMode at DM_High or above"), RenderStateHelper.IsRenderStateCreated());
		const FMassRenderISMFragment& RenderISMFragment = BuiltGroupView.GetFragmentData<FMassRenderISMFragment>();
		UTEST_TRUE(TEXT("The proxy build puts the overlay material in the proxy desc"),
			RenderISMFragment.InstancedStaticMeshSceneProxyDesc->OverlayMaterial == OverlayMaterial);
		const TArrayView<URuntimeVirtualTexture*>& ProxyDescRuntimeVirtualTextures = RenderISMFragment.InstancedStaticMeshSceneProxyDesc->RuntimeVirtualTextures;
		UTEST_EQUAL(TEXT("The proxy build puts one virtual texture in the proxy desc"), ProxyDescRuntimeVirtualTextures.Num(), 1);
		UTEST_TRUE(TEXT("The virtual texture of the proxy desc is the authored one"), ProxyDescRuntimeVirtualTextures[0] == RuntimeVirtualTexture);

		// The fragment holds the virtual texture weakly, so one that is gone by the next proxy build is left out of the proxy desc.
		RuntimeVirtualTexture->MarkAsGarbage();
		RenderStateHelper.InvalidateRenderState(/*Context*/nullptr);
		RunProcessor(Fixture, CreateProcessor);
		UTEST_TRUE(TEXT("The create pass builds the proxy again after the invalidation"), RenderStateHelper.IsRenderStateCreated());
		UTEST_EQUAL(TEXT("The second proxy build leaves the dead virtual texture out of the proxy desc")
			, RenderISMFragment.InstancedStaticMeshSceneProxyDesc->RuntimeVirtualTextures.Num(), 0);
	}
	else
	{
		AddInfo(TEXT("This process never renders, so no proxy is built and the proxy desc check is skipped."));
	}

	DestroyISMGroupEntity(*Fixture.EntityManager, Group);
	return true;
}

//-----------------------------------------------------------------------------
// Authored random IDs are kept when they cover every slot, and dropped with an ensure otherwise so the seeds generate them.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassISMGroupEntityRandomIDsTest, TEST_NAME_ROOT ".AuthoredRandomIDsAreCarriedWhenSlotAligned", MassISMGroupEntityInputsTests::WorldTestFlags)
bool FMassISMGroupEntityRandomIDsTest::RunTest(const FString& Parameters)
{
	using namespace MassISMGroupEntityInputsTests;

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

	const TArray<float> AuthoredRandomIDs = {0.25f, 0.5f, 0.75f};
	FMassISMGroupCreationParams AlignedParams = MakeThreeInstanceParams(Mesh);
	AlignedParams.PerInstanceRandomIDs = AuthoredRandomIDs;
	const FMassEntityHandle AlignedGroup = CreateISMGroupEntity(*Fixture.EntityManager, MoveTemp(AlignedParams));
	UTEST_TRUE(TEXT("The aligned group is built"), Fixture.EntityManager->IsEntityBuilt(AlignedGroup));
	const FMassRenderISMFragment& AlignedFragment = FMassEntityView(*Fixture.EntityManager, AlignedGroup).GetFragmentData<FMassRenderISMFragment>();
	UTEST_TRUE(TEXT("Slot-aligned random IDs are carried as authored"), AlignedFragment.PerInstanceRandomIDs == AuthoredRandomIDs);
	TArray<float> PublishedRandomIDs;
	BuildInstanceRandomIDs(AlignedFragment, PublishedRandomIDs);
	UTEST_TRUE(TEXT("BuildInstanceRandomIDs returns the authored random IDs"), PublishedRandomIDs == AuthoredRandomIDs);

	AddExpectedMessage(TEXT("random IDs for"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	FMassISMGroupCreationParams ShortParams = MakeThreeInstanceParams(Mesh);
	ShortParams.PerInstanceRandomIDs = {0.25f, 0.5f};
	const FMassEntityHandle ShortGroup = CreateISMGroupEntity(*Fixture.EntityManager, MoveTemp(ShortParams));
	UTEST_TRUE(TEXT("The short group is built"), Fixture.EntityManager->IsEntityBuilt(ShortGroup));
	const FMassRenderISMFragment& ShortFragment = FMassEntityView(*Fixture.EntityManager, ShortGroup).GetFragmentData<FMassRenderISMFragment>();
	UTEST_TRUE(TEXT("Random IDs that do not cover every slot are dropped"), ShortFragment.PerInstanceRandomIDs.IsEmpty());
	BuildInstanceRandomIDs(ShortFragment, PublishedRandomIDs);
	UTEST_EQUAL(TEXT("BuildInstanceRandomIDs generates one random ID per slot"), PublishedRandomIDs.Num(), ShortFragment.PerInstanceSMData.Num());

	DestroyISMGroupEntity(*Fixture.EntityManager, AlignedGroup);
	DestroyISMGroupEntity(*Fixture.EntityManager, ShortGroup);
	return true;
}

//-----------------------------------------------------------------------------
// InitializeFromDescriptorWithAssets fills the assets on top of the render settings InitializeFromDescriptor copies, such as DetailMode.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassISMGroupEntityAssetDescriptorTest, TEST_NAME_ROOT ".AssetDescriptorFillsTheAssets", MassISMGroupEntityInputsTests::WorldTestFlags)
bool FMassISMGroupEntityAssetDescriptorTest::RunTest(const FString& Parameters)
{
	using namespace MassISMGroupEntityInputsTests;

	UStaticMesh* Mesh = LoadCubeMesh(*this);
	if (Mesh == nullptr)
	{
		return false;
	}

	UMaterial* OverrideMaterial = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	UMaterial* OverlayMaterial = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	URuntimeVirtualTexture* RuntimeVirtualTexture = NewObject<URuntimeVirtualTexture>(GetTransientPackage(), NAME_None, RF_Transient);
	FISMComponentDescriptor Descriptor;
	Descriptor.StaticMesh = Mesh;
	Descriptor.OverrideMaterials.Add(OverrideMaterial);
	UMaterialInstanceConstant* RedundantInstance = NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient);
	RedundantInstance->Parent = OverrideMaterial;
	Descriptor.OverrideMaterials.Add(RedundantInstance);
	Descriptor.OverlayMaterial = OverlayMaterial;
	Descriptor.RuntimeVirtualTextures.Add(RuntimeVirtualTexture);
	Descriptor.DetailMode = DM_Epic;

	FMassISMGroupCreationParams Params;
	Params.InitializeFromDescriptorWithAssets(Descriptor);
	UTEST_TRUE(TEXT("The mesh is taken from the descriptor"), Params.StaticMesh.Get() == Mesh);
	UTEST_EQUAL(TEXT("Both override slots are carried"), Params.OverrideMaterials.Num(), 2);
	UTEST_TRUE(TEXT("Slot 0 holds the override"), Params.OverrideMaterials[0].Get() == OverrideMaterial);
	UTEST_TRUE(TEXT("A redundant non-asset instance is replaced by its parent"), Params.OverrideMaterials[1].Get() == OverrideMaterial);
	UTEST_TRUE(TEXT("The overlay material is taken from the descriptor"), Params.OverlayMaterial.Get() == OverlayMaterial);
	UTEST_EQUAL(TEXT("One virtual texture is carried"), Params.RuntimeVirtualTextures.Num(), 1);
	UTEST_TRUE(TEXT("The virtual texture is taken from the descriptor"), Params.RuntimeVirtualTextures[0].Get() == RuntimeVirtualTexture);
	UTEST_TRUE(TEXT("The detail mode is taken from the descriptor"), Params.DetailMode == DM_Epic);

	// InitializeFromDescriptor leaves the assets alone.
	FMassISMGroupCreationParams BaseParams;
	BaseParams.InitializeFromDescriptor(Descriptor);
	UTEST_FALSE(TEXT("The render-settings initializer does not touch the mesh"), BaseParams.StaticMesh.IsValid());
	UTEST_TRUE(TEXT("The render-settings initializer copies the detail mode"), BaseParams.DetailMode == DM_Epic);
	return true;
}

#if WITH_EDITOR
//-----------------------------------------------------------------------------
// An editor presentation selects the editor variant of the group archetype and seeds the editor state of the proxy desc.
//-----------------------------------------------------------------------------
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassISMGroupEntityEditorTest, TEST_NAME_ROOT ".EditorVisualizationSelectsTheEditorArchetype", MassISMGroupEntityInputsTests::WorldTestFlags)
bool FMassISMGroupEntityEditorTest::RunTest(const FString& Parameters)
{
	using namespace MassISMGroupEntityInputsTests;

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

	const FMassEntityHandle PlainGroup = CreateISMGroupEntity(*Fixture.EntityManager, MakeThreeInstanceParams(Mesh));
	UTEST_TRUE(TEXT("The plain group is built"), Fixture.EntityManager->IsEntityBuilt(PlainGroup));
	UTEST_NULL(TEXT("A group without editor presentation has no editor fragment"),
		FMassEntityView(*Fixture.EntityManager, PlainGroup).GetConstSharedFragmentDataPtr<FMassEditorVisualizationFragment>());

	FMassISMGroupCreationParams EditorParams = MakeThreeInstanceParams(Mesh);
	FMassEditorVisualizationFragment EditorVisualization;
	EditorVisualization.bShouldRenderSelected = true;
	EditorVisualization.bLevelInstanceEditingState = true;
	EditorParams.EditorVisualization = EditorVisualization;
	const FMassEntityHandle EditorGroup = CreateISMGroupEntity(*Fixture.EntityManager, MoveTemp(EditorParams));
	UTEST_TRUE(TEXT("The editor group is built"), Fixture.EntityManager->IsEntityBuilt(EditorGroup));
	const FMassEntityView EditorGroupView(*Fixture.EntityManager, EditorGroup);
	const FMassEditorVisualizationFragment* EditorFragment = EditorGroupView.GetConstSharedFragmentDataPtr<FMassEditorVisualizationFragment>();
	UTEST_NOT_NULL(TEXT("The editor presentation selects the editor archetype"), EditorFragment);
	UTEST_TRUE(TEXT("The editor presentation is carried as authored"), static_cast<bool>(EditorFragment->bShouldRenderSelected));
	const FInstancedStaticMeshSceneProxyDesc& EditorGroupDesc = *EditorGroupView.GetFragmentData<FMassRenderISMFragment>().InstancedStaticMeshSceneProxyDesc;
	UTEST_TRUE(TEXT("The selection state reaches the proxy desc"), static_cast<bool>(EditorGroupDesc.bShouldRenderSelected));
	UTEST_TRUE(TEXT("The level instance editing state reaches the proxy desc"), static_cast<bool>(EditorGroupDesc.bLevelInstanceEditingState));

	DestroyISMGroupEntity(*Fixture.EntityManager, PlainGroup);
	DestroyISMGroupEntity(*Fixture.EntityManager, EditorGroup);
	return true;
}
#endif // WITH_EDITOR

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
