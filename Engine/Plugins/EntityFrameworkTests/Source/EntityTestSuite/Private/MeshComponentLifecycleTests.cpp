// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/AssetTypes.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "EntityTypes.h"
#include "ExecutionManager.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "SceneGraphMassCVarNames.h"
#include "TransformEntityComponent.h"
#include "UObject/UObjectGlobals.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

namespace FMeshComponentLifecycleTests
{
	BEGIN_DEFINE_SPEC(FMeshComponentLifecycleSpec, "SceneGraph.MeshComponent.Lifecycle", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
		TUniquePtr<FScopedCVar<int32>> WorldDetailModeCVar;
		TUniquePtr<FScopedCVar<bool>> MassRenderingCVar;
		UWorld* World = nullptr;
		verse::entity* Entity = nullptr;
		verse::mesh_component* MeshComponent = nullptr;

		/** An entity with a transform and a mesh_component drawing the engine cube, initialized and added to the scene. */
		void MakeEntity()
		{
			UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			Entity = NewObject<verse::entity>(World, NAME_None, RF_Transient);
			verse::transform_component* TransformComponent = NewObject<verse::transform_component>(Entity, NAME_None, RF_Transient);
			MeshComponent = NewObject<verse::mesh_component>(Entity, NAME_None, RF_Transient);
			verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
			MeshAsset->SetAssetPath(Cube->GetPathName());
			MeshComponent->Mesh.Init(MeshAsset, MeshComponent);

			TArray<TNotNull<verse::component*>, TInlineAllocator<2>> Components;
			Components.Add(TransformComponent);
			Components.Add(MeshComponent);
			Entity->AddComponentsNative(Components);

			FEntityAutomationAccess::NotifyInitialize(Entity, World);
			FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
		}

		bool IsImplInWorld() const
		{
			FMeshEntityComponentImpl* Impl = MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>();
			return Impl != nullptr && Impl->IsAddedToWorld();
		}
	END_DEFINE_SPEC(FMeshComponentLifecycleSpec)

	void FMeshComponentLifecycleSpec::Define()
	{
		BeforeEach([this]()
		{
			// These specs check the static mesh implementation, which a mesh_component only gets with Mass rendering off.
			MassRenderingCVar = MakeUnique<FScopedCVar<bool>>(UE::SceneGraphConfig::MassRenderingEnabledCVarName, false);
			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Game);
			World = TestContext->TestWorld;
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
		});

		AfterEach([this]()
		{
			if (Entity != nullptr)
			{
				FEntityTestHelpers::RemoveTedsEntityData(Entity);
				FEntityAutomationAccess::Shutdown(Entity, World);
			}
			Entity = nullptr;
			MeshComponent = nullptr;
			WorldDetailModeCVar.Reset();
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			World = nullptr;
			TestContext.Reset();
			MassRenderingCVar.Reset();
		});

		Describe("Enable", [this]()
		{
			It("ReAddsTheImplementationToTheWorldWhenTheDetailModeAllowsIt", [this]()
			{
				WorldDetailModeCVar = MakeUnique<FScopedCVar<int32>>(TEXT("r.DetailMode"), 3);
				MakeEntity();
				ENTITY_TEST_TRUE(TEXT("The implementation starts in the world"), IsImplInWorld());

				MeshComponent->Disable();
				ENTITY_TEST_FALSE(TEXT("Disabling takes it out of the world"), IsImplInWorld());
				MeshComponent->Enable();
				ENTITY_TEST_TRUE(TEXT("Enabling puts it back"), IsImplInWorld());
			});

			It("KeepsAnImplementationCulledByTheDetailModeOutOfTheWorld", [this]()
			{
				WorldDetailModeCVar = MakeUnique<FScopedCVar<int32>>(TEXT("r.DetailMode"), 0);
				MakeEntity();
				MeshComponent->SetDetailMode(Edetail_mode::Epic);
				ENTITY_TEST_FALSE(TEXT("The detail mode culls the implementation"), IsImplInWorld());

				MeshComponent->Disable();
				MeshComponent->Enable();
				ENTITY_TEST_FALSE(TEXT("Enabling does not bypass the detail mode"), IsImplInWorld());

				MeshComponent->SetDetailMode(Edetail_mode::Low);
				ENTITY_TEST_TRUE(TEXT("Lowering the required detail brings it back"), IsImplInWorld());
			});
		});
	}
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
