// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA

#include "Engine/StaticMesh.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "MassEngineTypes.h"
#include "Materials/Material.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "MeshEntityComponent.h"
#include "MeshMassPresentation.h"
#include "MetaData/MeshComponentMetaData.h"
#include "MetaData/MeshComponentMetaDataReaders.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"
#include "UObject/Package.h"

#define TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.Detached"

// What a detached Mass entity is worth: built from a mesh component's recorded values (UE::SceneGraphMass::AddMeshToDetachedEntity), it
// carries the very const shared fragment values the loaded component stages, so the same processors present both the same way.
namespace SceneGraphMassTests::DetachedMesh
{

using SceneGraphTestFixtures::FScopedBoolCVar;
using SceneGraphTestFixtures::FSceneGraphMassTestFixture;
using SceneGraphTestFixtures::WorldTestFlags;
using UE::SceneGraphAPI::Mass::FDetachedMassEntityDesc;
using UE::SceneGraphAPI::Mass::FDetachedMassEntitySharedDesc;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassDetachedMeshMatchesLoadedEntityTest, TEST_NAME_ROOT ".MeshMatchesLoadedEntity", WorldTestFlags)
bool FSceneGraphMassDetachedMeshMatchesLoadedEntityTest::RunTest(const FString& Parameters)
{
	const UE::Mass::Test::FInProgressTestScope TestScope;
	// The implementation factory is picked when the component initializes, so the override must be in place before the mesh child is created.
	const FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FSceneGraphMassTestFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}
	UWorld* World = Fixture.WorldWrapper.GetTestWorld();

	// A loaded mesh entity, with authored flags off their defaults
	verse::entity* Child = nullptr;
	verse::mesh_component* MeshComponent = Fixture.CreateDetachedMeshChild(*this, Child);
	if (!MeshComponent)
	{
		return false;
	}
	MeshComponent->SetCastShadow(false);
	MeshComponent->SetTranslucencySortPriority(5);
	UTEST_TRUE(TEXT("Adding the mesh child outside Mass processing succeeds"), Fixture.RootEntity->AddEntitiesNative({ Child }));
	const FMassEntityView LoadedView = UE::SceneGraphAPI::Mass::GetEntityView(Child);
	UTEST_TRUE(TEXT("The mesh child's Mass entity is built"), LoadedView.IsValid());

	// The values its metadata records, as the readers give them for an entity that is not loaded
	FEntityMetaDataMeshComponentValues Values;
	UE::EntityMetaData::Read::ReadLiveMeshComponentValues(*MeshComponent, Values);
	UTEST_TRUE(TEXT("The values put the mesh in the world"), UE::SceneGraphMass::IsMeshInWorld(Values));
	FEntityMetaDataMeshComponentCollision Collision;
	UE::EntityMetaData::Read::ReadLiveMeshComponentCollision(*MeshComponent, Collision);
	const UStaticMesh* StaticMesh = Cast<UStaticMesh>(MeshComponent->GetUEAsset());
	UTEST_NOT_NULL(TEXT("The mesh component draws a static mesh"), StaticMesh);

	const TSharedRef<FDetachedMassEntitySharedDesc> Shared = MakeShared<FDetachedMassEntitySharedDesc>();
	UE::SceneGraphMass::AddMeshToDetachedEntity(Values, Collision, *StaticMesh, /*OverrideMaterials*/ {}, *Shared);
	FDetachedMassEntityDesc Desc;
	Desc.Fragments.Add(FInstancedStruct::Make(FTransformFragment(Fixture.InitialTransform)));
	Desc.Shared = Shared;

	TArray<FMassEntityHandle> Handles;
	UTEST_TRUE(TEXT("The detached entity is created"), UE::SceneGraphAPI::Mass::CreateDetachedMassEntities(World, MakeArrayView(&Desc, 1), Handles));
	UTEST_TRUE(TEXT("The detached entity is built"), Handles.Num() == 1 && Fixture.EntityManager->IsEntityValid(Handles[0]) && Fixture.EntityManager->IsEntityBuilt(Handles[0]));
	const FMassEntityView DetachedView(*Fixture.EntityManager, Handles[0]);

	// Const shared values are interned by value: the same instance means Mass sees the same value on both entities
	UTEST_NOT_NULL(TEXT("The loaded entity carries a static mesh fragment"), LoadedView.GetConstSharedFragmentDataPtr<FMassStaticMeshFragment>());
	UTEST_TRUE(TEXT("The static mesh fragment is the loaded entity's")
		, DetachedView.GetConstSharedFragmentDataPtr<FMassStaticMeshFragment>() == LoadedView.GetConstSharedFragmentDataPtr<FMassStaticMeshFragment>());
	UTEST_NOT_NULL(TEXT("The loaded entity carries a visualization fragment"), LoadedView.GetConstSharedFragmentDataPtr<FMassVisualizationMeshFragment>());
	UTEST_TRUE(TEXT("The visualization fragment is the loaded entity's")
		, DetachedView.GetConstSharedFragmentDataPtr<FMassVisualizationMeshFragment>() == LoadedView.GetConstSharedFragmentDataPtr<FMassVisualizationMeshFragment>());
	UTEST_FALSE(TEXT("The authored flag reached the detached entity"), static_cast<bool>(DetachedView.GetConstSharedFragmentData<FMassVisualizationMeshFragment>().CastShadow));
	// Collidable is on by default and the fragment's CollisionEnabled off: on means the component's value was carried over
	UTEST_TRUE(TEXT("Collidable reached the detached entity"), static_cast<bool>(DetachedView.GetConstSharedFragmentData<FMassVisualizationMeshFragment>().CollisionEnabled));
	UTEST_TRUE(TEXT("Neither entity overrides materials, or both do")
		, (DetachedView.GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>() != nullptr) == (LoadedView.GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>() != nullptr));
	UTEST_TRUE(TEXT("Both entities are ISM candidates, or neither is")
		, DetachedView.HasTag<FMassRenderISMCandidateTag>() == LoadedView.HasTag<FMassRenderISMCandidateTag>());
#if WITH_EDITOR
	UTEST_TRUE(TEXT("The editor visualization fragment is the loaded entity's")
		, DetachedView.GetConstSharedFragmentDataPtr<FMassEditorVisualizationFragment>() == LoadedView.GetConstSharedFragmentDataPtr<FMassEditorVisualizationFragment>());
#endif // WITH_EDITOR

	UE::SceneGraphAPI::Mass::DestroyDetachedMassEntities(World, Handles);
	Fixture.EntityManager->FlushCommands();
	UTEST_FALSE(TEXT("The detached entity is destroyed"), Fixture.EntityManager->IsEntityValid(Handles[0]));
	UTEST_TRUE(TEXT("The loaded entity is untouched"), UE::SceneGraphAPI::Mass::GetEntityView(Child).IsValid());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassDetachedMeshOverrideMaterialsTest, TEST_NAME_ROOT ".MeshOverrideMaterials", WorldTestFlags)
bool FSceneGraphMassDetachedMeshOverrideMaterialsTest::RunTest(const FString& Parameters)
{
	UStaticMesh* StaticMesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	UMaterial* AssignedMaterial = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	const FEntityMetaDataMeshComponentValues Values;
	const FEntityMetaDataMeshComponentCollision Collision;

	const auto FindOverrideMaterials = [](const FDetachedMassEntitySharedDesc& Desc)
	{
		return Desc.ConstSharedFragments.FindByPredicate([](const FInstancedStruct& Fragment)
		{
			return Fragment.GetScriptStruct() == FMassOverrideMaterialsFragment::StaticStruct();
		});
	};

	// Slot aligned overrides are staged as they are given: a null slot keeps the mesh's own material
	const TArray<TObjectPtr<UMaterialInterface>> SlotMaterials = {nullptr, AssignedMaterial, nullptr};
	FDetachedMassEntitySharedDesc Overridden;
	UE::SceneGraphMass::AddMeshToDetachedEntity(Values, Collision, *StaticMesh, SlotMaterials, Overridden);
	const FInstancedStruct* OverrideMaterials = FindOverrideMaterials(Overridden);
	UTEST_NOT_NULL(TEXT("Override materials give the detached entity an override materials fragment"), OverrideMaterials);
	const TArray<TWeakObjectPtr<UMaterialInterface>>& Materials = OverrideMaterials->Get<FMassOverrideMaterialsFragment>().OverrideMaterials;
	UTEST_EQUAL(TEXT("One entry per slot"), Materials.Num(), 3);
	UTEST_NULL(TEXT("The first slot is not overridden"), Materials[0].Get());
	UTEST_TRUE(TEXT("The override is at its slot's index"), Materials[1].Get() == AssignedMaterial);
	UTEST_NULL(TEXT("The last slot is not overridden"), Materials[2].Get());

	// No override, no fragment: the detached entity then shares its archetype with the loaded entities that override nothing
	FDetachedMassEntitySharedDesc NotOverridden;
	UE::SceneGraphMass::AddMeshToDetachedEntity(Values, Collision, *StaticMesh, /*OverrideMaterials*/ {}, NotOverridden);
	UTEST_NULL(TEXT("No override materials, no override materials fragment"), FindOverrideMaterials(NotOverridden));

	return true;
}

} // namespace SceneGraphMassTests::DetachedMesh

#undef TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
