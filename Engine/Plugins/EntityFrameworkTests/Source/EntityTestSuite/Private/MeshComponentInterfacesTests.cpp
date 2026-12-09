// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/AssetTypes.h"
#include "Components/ComponentInterfaces.h"
#include "Components/ComponentInterfaceIterator.h"
#include "CoreGlobals.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntitySkeletalAnimationTests.h"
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

namespace FMeshComponentInterfacesTests
{
	BEGIN_DEFINE_SPEC(FMeshComponentInterfacesSpec, "SceneGraph.MeshComponent.Interfaces", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
		TUniquePtr<FScopedCVar<bool>> MassRenderingCVar;
		UWorld* World = nullptr;
		UStaticMesh* StaticMesh = nullptr;
		USkeletalMesh* SkeletalMesh = nullptr;
		verse::entity* Entity = nullptr;
		verse::mesh_component* MeshComponent = nullptr;

		/** An entity with a transform and a mesh_component drawing InMesh, initialized and added to the scene. */
		void MakeEntity(UStaticMesh* InMesh, bool bWantsImplementation)
		{
			Entity = NewObject<verse::entity>(World, NAME_None, RF_Transient);
			verse::transform_component* TransformComponent = NewObject<verse::transform_component>(Entity, NAME_None, RF_Transient);
			MeshComponent = NewObject<verse::mesh_component>(Entity, NAME_None, RF_Transient);
			MeshComponent->SetWantsImplementation(bWantsImplementation);
			verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
			MeshAsset->SetAssetPath(InMesh->GetPathName());
			MeshComponent->Mesh.Init(MeshAsset, MeshComponent);

			TArray<TNotNull<verse::component*>, TInlineAllocator<2>> Components;
			Components.Add(TransformComponent);
			Components.Add(MeshComponent);
			Entity->AddComponentsNative(Components);

			FEntityAutomationAccess::NotifyInitialize(Entity, World);
			FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
		}

		/**
		 * An entity with a transform and a test_skeletal_mesh_component drawing the skeletal cube, initialized and added to the scene.
		 * The skinned implementation requires a component with skeletal animation, which a plain mesh_component lacks.
		 */
		void MakeSkeletalMeshEntity()
		{
			Entity = NewObject<verse::entity>(World, NAME_None, RF_Transient);
			verse::transform_component* TransformComponent = NewObject<verse::transform_component>(Entity, NAME_None, RF_Transient);
			TArray<TNotNull<verse::component*>, TInlineAllocator<1>> Components;
			Components.Add(TransformComponent);
			Entity->AddComponentsNative(Components);
			MeshComponent = FEntityAutomationAccess::CreateComponent<verse::test_skeletal_mesh_component>(Entity);

			FEntityAutomationAccess::NotifyInitialize(Entity, World);
			FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
		}

		template<typename T>
		TArray<T*> Resolve() const
		{
			TArray<T*> Interfaces;
			TComponentInterfaceProvider<T>::Provides(MeshComponent, Interfaces);
			return Interfaces;
		}
	END_DEFINE_SPEC(FMeshComponentInterfacesSpec)

	void FMeshComponentInterfacesSpec::Define()
	{
		BeforeEach([this]()
		{
			// The static mesh specs check the static mesh implementation, which a mesh_component only gets with Mass rendering off.
			MassRenderingCVar = MakeUnique<FScopedCVar<bool>>(UE::SceneGraphConfig::MassRenderingEnabledCVarName, false);
			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Game);
			World = TestContext->TestWorld;
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			StaticMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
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
			StaticMesh = nullptr;
			SkeletalMesh = nullptr;
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			World = nullptr;
			TestContext.Reset();
			MassRenderingCVar.Reset();
		});

		Describe("StaticMesh", [this]()
		{
			It("ResolvesItsImplementationAsTheOnlyPrimitiveAndStaticMeshInterface", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Cube loaded"), StaticMesh);
				MakeEntity(StaticMesh, true);
				FMeshEntityComponentImpl* MeshImpl = MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>();
				ENTITY_TEST_NOT_NULL(TEXT("A static mesh gets a single-primitive implementation"), MeshImpl);

				const TArray<IPrimitiveComponent*> Primitives = Resolve<IPrimitiveComponent>();
				ENTITY_TEST_EQUAL(TEXT("One primitive"), 1, Primitives.Num());
				ENTITY_TEST_TRUE(TEXT("The primitive is the implementation"), Primitives[0] == static_cast<IPrimitiveComponent*>(MeshImpl));

				const TArray<IStaticMeshComponent*> StaticMeshes = Resolve<IStaticMeshComponent>();
				ENTITY_TEST_EQUAL(TEXT("One static mesh interface"), 1, StaticMeshes.Num());
				ENTITY_TEST_TRUE(TEXT("The static mesh interface draws the cube"), StaticMeshes[0]->GetStaticMesh() == StaticMesh);

				ENTITY_TEST_EQUAL(TEXT("No skinned mesh interface"), 0, Resolve<ISkinnedMeshComponent>().Num());
			});

			It("IsVisitedOnceByTheObjectCacheIterator", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Cube loaded"), StaticMesh);
				MakeEntity(StaticMesh, true);
				IPrimitiveComponent* Primitive = MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>();
				ENTITY_TEST_NOT_NULL(TEXT("A static mesh gets a single-primitive implementation"), Primitive);

				int32 NumVisits = 0;
				for (TComponentInterfaceIterator<IPrimitiveComponent> InterfaceIt; InterfaceIt; ++InterfaceIt)
				{
					NumVisits += (*InterfaceIt == Primitive) ? 1 : 0;
				}
				ENTITY_TEST_EQUAL(TEXT("The object cache iterator visits the implementation once"), 1, NumVisits);
			});

			It("VisitsItsImplementationOnceThroughTheCallbackForm", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Cube loaded"), StaticMesh);
				MakeEntity(StaticMesh, true);
				IPrimitiveComponent* Primitive = MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>();
				ENTITY_TEST_NOT_NULL(TEXT("A static mesh gets a single-primitive implementation"), Primitive);

				TArray<IPrimitiveComponent*> Visited;
				TComponentInterfaceProvider<IPrimitiveComponent>::Provides(MeshComponent, [&Visited](IPrimitiveComponent* Interface)
				{
					Visited.Add(Interface);
					return EIteration::Continue;
				});
				ENTITY_TEST_EQUAL(TEXT("One primitive visited"), 1, Visited.Num());
				ENTITY_TEST_TRUE(TEXT("The visited primitive is the implementation"), Visited[0] == Primitive);
			});

			It("ResolvesNothingWithoutAnImplementation", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Cube loaded"), StaticMesh);
				MakeEntity(StaticMesh, false);
				ENTITY_TEST_EQUAL(TEXT("No primitive"), 0, Resolve<IPrimitiveComponent>().Num());
				ENTITY_TEST_EQUAL(TEXT("No static mesh interface"), 0, Resolve<IStaticMeshComponent>().Num());
			});
		});

		// Two modules answer for one component here: Component resolves the primitive, EntitySkeletalAnimation the skinned mesh interface
		Describe("SkeletalMesh", [this]()
		{
			It("ResolvesItsImplementationAsTheOnlyPrimitiveAndSkinnedMeshInterface", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				MakeSkeletalMeshEntity();
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal mesh component created"), MeshComponent);
				FMeshEntityComponentImpl* MeshImpl = MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>();
				ENTITY_TEST_NOT_NULL(TEXT("A skeletal mesh gets a single-primitive implementation"), MeshImpl);

				const TArray<IPrimitiveComponent*> Primitives = Resolve<IPrimitiveComponent>();
				ENTITY_TEST_EQUAL(TEXT("One primitive"), 1, Primitives.Num());
				ENTITY_TEST_TRUE(TEXT("The primitive is the implementation"), Primitives[0] == static_cast<IPrimitiveComponent*>(MeshImpl));

				const TArray<ISkinnedMeshComponent*> SkinnedMeshes = Resolve<ISkinnedMeshComponent>();
				ENTITY_TEST_EQUAL(TEXT("One skinned mesh interface"), 1, SkinnedMeshes.Num());
				ENTITY_TEST_TRUE(TEXT("The skinned mesh interface draws the skeletal cube"), SkinnedMeshes[0]->GetSkinnedAsset() == SkeletalMesh);
				ENTITY_TEST_TRUE(TEXT("The skinned mesh interface leads to the same primitive"), SkinnedMeshes[0]->GetPrimitiveComponentInterface() == Primitives[0]);

				ENTITY_TEST_EQUAL(TEXT("No static mesh interface"), 0, Resolve<IStaticMeshComponent>().Num());
			});

			It("IsVisitedOnceByTheObjectCacheIterators", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal cube loaded"), SkeletalMesh);
				MakeSkeletalMeshEntity();
				ENTITY_TEST_NOT_NULL(TEXT("Skeletal mesh component created"), MeshComponent);
				IPrimitiveComponent* Primitive = MeshComponent->GetImplementationAs<FMeshEntityComponentImpl>();
				ENTITY_TEST_NOT_NULL(TEXT("A skeletal mesh gets a single-primitive implementation"), Primitive);
				ISkinnedMeshComponent* SkinnedMesh = TComponentInterfaceProvider<ISkinnedMeshComponent>::Provides(MeshComponent);
				ENTITY_TEST_NOT_NULL(TEXT("The skinned mesh interface resolves"), SkinnedMesh);

				int32 NumPrimitiveVisits = 0;
				for (TComponentInterfaceIterator<IPrimitiveComponent> InterfaceIt; InterfaceIt; ++InterfaceIt)
				{
					NumPrimitiveVisits += (*InterfaceIt == Primitive) ? 1 : 0;
				}
				ENTITY_TEST_EQUAL(TEXT("The primitive iterator visits the implementation once"), 1, NumPrimitiveVisits);

				int32 NumSkinnedMeshVisits = 0;
				for (TComponentInterfaceIterator<ISkinnedMeshComponent> InterfaceIt; InterfaceIt; ++InterfaceIt)
				{
					NumSkinnedMeshVisits += (*InterfaceIt == SkinnedMesh) ? 1 : 0;
				}
				ENTITY_TEST_EQUAL(TEXT("The skinned mesh iterator visits the implementation once"), 1, NumSkinnedMeshVisits);
			});
		});
	}
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
