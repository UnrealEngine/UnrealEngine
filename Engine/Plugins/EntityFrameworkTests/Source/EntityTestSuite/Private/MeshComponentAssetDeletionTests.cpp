// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/AssetTypes.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "EntityTypes.h"
#include "MeshEntityComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopedCVar.h"
#include "SceneGraphMassCVarNames.h"
#include "TransformEntityComponent.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR && WITH_VERSE_ASSET_PATH_CHECKS && WITH_DEV_AUTOMATION_TESTS

#include "ObjectTools.h"

namespace FMeshComponentAssetDeletionTests
{
	// Editor only: ObjectTools::ForceDeleteObjects updates the asset registry, which asserts outside the editor.
	BEGIN_DEFINE_SPEC(FMeshComponentAssetDeletionSpec, "SceneGraph.MeshComponent.AssetDeletion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
		TUniquePtr<FScopedCVar<bool>> MassRenderingCVar;
		// Not GC-tracked: the world is owned by TestContext and the entity is outered to it, and AfterEach nulls both before TestContext is reset.
		UWorld* World = nullptr;
		verse::entity* Entity = nullptr;
	END_DEFINE_SPEC(FMeshComponentAssetDeletionSpec)

	void FMeshComponentAssetDeletionSpec::Define()
	{
		BeforeEach([this]()
		{
			// The static mesh implementation, which a mesh_component only gets with Mass rendering off, is the one that draws the deleted mesh.
			MassRenderingCVar = MakeUnique<FScopedCVar<bool>>(UE::SceneGraphConfig::MassRenderingEnabledCVarName, false);
			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Game);
			World = TestContext->TestWorld;
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
		});

		AfterEach([this]()
		{
			UVerseAssetPtr::SetSnapshotReportHandlerForTests(nullptr);
			if (Entity != nullptr)
			{
				FEntityTestHelpers::RemoveTedsEntityData(Entity);
				FEntityAutomationAccess::Shutdown(Entity, World);
			}
			Entity = nullptr;
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			World = nullptr;
			TestContext.Reset();
			MassRenderingCVar.Reset();
		});

		It("ForceDeletingTheDrawnStaticMeshClearsTheMeshPathWithoutReportingItToTheSnapshotConsumer", [this]()
		{
			// A static mesh in its own package, as one in a project's content.
			const FString PackageName = FString::Printf(TEXT("/Temp/MeshComponentAssetDeletion_%s/SM_Deleted"), *FGuid::NewGuid().ToString());
			UStaticMesh* StaticMesh = NewObject<UStaticMesh>(CreatePackage(*PackageName), TEXT("SM_Deleted"), RF_Public | RF_Standalone);

			// An initialized mesh_component drawing it, which registers as a snapshot consumer of its mesh.
			Entity = NewObject<verse::entity>(World, NAME_None, RF_Transient);
			verse::transform_component* TransformComponent = NewObject<verse::transform_component>(Entity, NAME_None, RF_Transient);
			verse::mesh_component* MeshComponent = NewObject<verse::mesh_component>(Entity, NAME_None, RF_Transient);
			verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
			MeshAsset->SetAssetPath(StaticMesh->GetPathName());
			MeshComponent->Mesh.Init(MeshAsset, MeshComponent);

			TArray<TNotNull<verse::component*>, TInlineAllocator<2>> Components;
			Components.Add(TransformComponent);
			Components.Add(MeshComponent);
			Entity->AddComponentsNative(Components);
			FEntityAutomationAccess::NotifyInitialize(Entity, World);
			FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
			ENTITY_TEST_TRUE(TEXT("The mesh resolves the static mesh before the delete"), MeshAsset->Get(/*bLoadIfNotFound*/ true) == StaticMesh);

			// Reports are captured instead of raised as ensures, so a report fails the test rather than the run.
			int32 NumReports = 0;
			UVerseAssetPtr::SetSnapshotReportHandlerForTests([&NumReports](const UVerseAssetPtr&, const FSoftObjectPath&, const FSoftObjectPath&, int32)
				{
					++NumReports;
				});
			const int32 NumDeleted = ObjectTools::ForceDeleteObjects({ StaticMesh }, /*ShowConfirmation*/ false);
			UVerseAssetPtr::SetSnapshotReportHandlerForTests(nullptr);

			ENTITY_TEST_EQUAL(TEXT("The force delete deletes the static mesh"), NumDeleted, 1);
			ENTITY_TEST_TRUE(TEXT("The mesh path is cleared"), MeshAsset->GetSoftObjectPath().IsNull());
			ENTITY_TEST_NULL(TEXT("The mesh resolves nothing"), MeshAsset->Get(/*bLoadIfNotFound*/ true));
			ENTITY_TEST_EQUAL(TEXT("Clearing the deleted mesh's path is not reported as a path change under a snapshot consumer"), NumReports, 0);
		});
	}
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR && WITH_VERSE_ASSET_PATH_CHECKS && WITH_DEV_AUTOMATION_TESTS
