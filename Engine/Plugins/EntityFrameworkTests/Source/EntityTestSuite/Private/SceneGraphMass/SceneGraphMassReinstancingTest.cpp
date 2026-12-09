// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "EntityPrefab.h"
#include "EntityTestUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "LevelEntity.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "MeshEntityComponent.h"
#include "Misc/NotNull.h"
#include "SceneGraphMassCVarNames.h"
#include "SceneGraphTestFixtures.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_TEST_NAME_ROOT "System.Engine.SceneGraph.Mass.Editor"

namespace SceneGraphMassTests::Reinstancing
{

/**
 * Collects garbage, then has the registry destroy the typed elements the collected entities gave up.
 * That destruction is where the registry warns about an element something still references.
 * The registry runs it at the end of the engine frame, which a test only reaches after it tore its world down and flushed every holder away.
 */
static void CollectGarbageAndDestroyReleasedElements()
{
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	if (UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance())
	{
		Registry->ProcessDeferredElementsToDestroy();
	}
}

} // namespace SceneGraphMassTests::Reinstancing

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphMassRecompiledPrefabDestroysReplacedMassEntityTest, UE_TEST_NAME_ROOT ".RecompiledPrefabDestroysReplacedMassEntity"
	, SceneGraphTestFixtures::EditorWorldTestFlags)
bool FSceneGraphMassRecompiledPrefabDestroysReplacedMassEntityTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphTestFixtures;

	// Entities earlier tests left behind are collected first, so their warnings stay out of this test's count.
	SceneGraphMassTests::Reinstancing::CollectGarbageAndDestroyReleasedElements();

	FScopedBoolCVar EnableMassRendering{UE::SceneGraphConfig::MassRenderingEnabledCVarName, true};
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this, EWorldType::Editor))
	{
		return false;
	}

	UEntityPrefab* Prefab = FEntityTestHelpers::LoadPrefabAsset(TEXT("/EntityFrameworkTests/MaterialsTest"), TEXT("Prefab_MaterialsTest"));
	UTEST_NOT_NULL(TEXT("The prefab is loaded"), Prefab);

	// Under the level entity rather than the root simulation entity, which leaves a reinstanced entity in its created state.
	// The prefab has no mesh of its own, so its instance gets one before entering the scene.
	const TNotNull<ALevelEntity*> LevelEntityActor = ALevelEntity::GetOrCreateLevelEntityActor(Fixture.WorldWrapper.GetTestWorld()->PersistentLevel);
	const TNotNull<verse::entity*> LevelEntity = LevelEntityActor->GetLevelEntity();
	verse::entity* Instance = LevelEntity->CreateEntityNative(TSubclassOf<verse::entity>(Prefab->GeneratedClass.Get()));
	UTEST_TRUE(TEXT("The prefab instance is created detached"), Instance != nullptr && Instance->RemoveFromParentNative());
	verse::mesh_component* MeshComponent = Instance->GetOrCreateComponentByType<verse::mesh_component>();
	UTEST_TRUE(TEXT("The prefab instance gets a mesh"), MeshComponent != nullptr && BindCubeMesh(*this, MeshComponent));
	UTEST_TRUE(TEXT("Adding the prefab instance to the scene succeeds"), LevelEntity->AddEntitiesNative({ Instance }));
	const FMassEntityHandle ReplacedMassEntity = UE::SceneGraphAPI::Mass::GetEntityView(Instance).GetEntity();
	UTEST_TRUE(TEXT("The instance has a Mass representation"), Fixture.EntityManager->IsEntityActive(ReplacedMassEntity));
	const FMassTypeElementFragment* TypeElementFragment = Fixture.EntityManager->GetFragmentDataPtr<FMassTypeElementFragment>(ReplacedMassEntity);
	UTEST_TRUE(TEXT("The Mass entity carries the instance's typed element"), TypeElementFragment != nullptr && TypeElementFragment->TypeElementHandle.IsSet());

	// A recompile replaces every instance of the prefab with a new object and tears the old one down without taking it out of the scene.
	// That teardown has to destroy the old instance's Mass entity: nothing else knows about it once the instance is collected.
	const TWeakObjectPtr<verse::entity> WeakReplacedInstance(Instance);
	FKismetEditorUtilities::CompileBlueprint(Prefab, EBlueprintCompileOptions::SkipSave | EBlueprintCompileOptions::SkipGarbageCollection);
	Fixture.EntityManager->FlushCommands();
	UTEST_FALSE(TEXT("The Mass entity of the replaced instance is destroyed"), Fixture.EntityManager->IsEntityActive(ReplacedMassEntity));

	const int32 WarningsBeforeCollection = ExecutionInfo.GetWarningTotal();
	SceneGraphMassTests::Reinstancing::CollectGarbageAndDestroyReleasedElements();
	UTEST_FALSE(TEXT("The replaced instance is collected"), WeakReplacedInstance.IsValid());
	return TestEqual(TEXT("Collecting the replaced instance logs no warning"), ExecutionInfo.GetWarningTotal(), WarningsBeforeCollection);
}

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
