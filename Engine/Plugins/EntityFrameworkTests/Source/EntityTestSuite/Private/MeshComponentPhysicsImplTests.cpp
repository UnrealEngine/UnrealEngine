// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/AssetTypes.h"
#include "CoreGlobals.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntitySkeletalAnimationTests.h"
#include "EntityTestUtils.h"
#include "EntityTypes.h"
#include "ExecutionManager.h"
#include "MeshEntityComponent.h"
#include "MeshEntityComponentImpl.h"
#include "MeshEntityComponentPhysicsImpl.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "RigidBodyComponent.h"
#include "SceneGraphMassCVarNames.h"
#include "TransformEntityComponent.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "VerseContentScope.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

namespace FMeshComponentPhysicsImplTests
{
	/** A physics implementation that records what the component asks of it, along with whether the render implementation was in the world at the time. */
	struct FTestPhysicsImpl final : public FMeshEntityComponentPhysicsImpl
	{
		FTestPhysicsImpl(verse::mesh_component& InOwner, TArray<FString>& InLog)
			: FMeshEntityComponentPhysicsImpl(InOwner)
			, Log(InLog)
		{
		}

		virtual void AddToPhysicsScene(const FTransform& InTransform) override
		{
			Log.Add(FString::Printf(TEXT("Add(render=%d)"), IsRenderImplInWorld()));
		}

		virtual void RemoveFromPhysicsScene() override
		{
			Log.Add(FString::Printf(TEXT("Remove(render=%d)"), IsRenderImplInWorld()));
		}

		virtual void SetTransform(const FTransform& InTransform) override
		{
		}

		virtual void SetIsCollidable(bool bInCollidable) override
		{
			Log.Add(FString::Printf(TEXT("Collidable=%d"), bInCollidable));
		}

		virtual void SetIsQueryable(bool bInQueryable) override
		{
			Log.Add(FString::Printf(TEXT("Queryable=%d"), bInQueryable));
		}

		virtual void SetCanAffectNavigation(bool bInCanAffectNavigation) override
		{
			Log.Add(FString::Printf(TEXT("Navigation=%d"), bInCanAffectNavigation));
		}

		virtual IPhysicsBodyInstanceOwner* ResolvePhysicsBodyInstanceOwner(Chaos::FConstPhysicsObjectHandle PhysicsObject) override
		{
			Log.Add(TEXT("Resolve"));
			return nullptr;
		}

		virtual bool SupportsCollisionEvents() const override
		{
			// Contacts are only dispatched from the component's rigid body, which this physics never puts in the scene.
			return false;
		}

	private:
		bool IsRenderImplInWorld() const
		{
			FMeshEntityComponentImpl* RenderImpl = Owner->GetImplementationAs<FMeshEntityComponentImpl>();
			return RenderImpl != nullptr && RenderImpl->IsAddedToWorld();
		}

		TArray<FString>& Log;
	};

	/** Reaches the protected CollisionEvent of a mesh_component, so a Verse listener can be subscribed to it. */
	struct FMeshComponentCollisionEventAccess : public verse::mesh_component
	{
		static TInterfaceInstance<verse::listenable> GetCollisionEvent(verse::mesh_component& InMeshComponent)
		{
			return (InMeshComponent.*(&FMeshComponentCollisionEventAccess::CollisionEvent)).Get();
		}
	};

	BEGIN_DEFINE_SPEC(FMeshComponentPhysicsImplSpec, "SceneGraph.MeshComponent.PhysicsImpl", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
		TUniquePtr<FScopedCVar<int32>> WorldDetailModeCVar;
		TUniquePtr<FScopedCVar<bool>> MassRenderingCVar;
		UWorld* World = nullptr;
		verse::entity* Entity = nullptr;
		verse::mesh_component* MeshComponent = nullptr;
		FName RegisteredFactoryClassName;
		int32 NumTestImplsCreated = 0;
		TArray<FString> PhysicsLog;
		TStrongObjectPtr<verse::skeletal_animation_test_event_sink> CollisionEventSink;

		/**
		 * An entity with a transform and a mesh_component drawing the engine cube, initialized but kept out of the scene so nothing drives its
		 * physics. bWithRigidBodyComponent adds the rigid_body_component a script would add to make the mesh dynamic.
		 */
		void MakeInitializedEntity(bool bWithRigidBodyComponent = false)
		{
			UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			Entity = NewObject<verse::entity>(World, NAME_None, RF_Transient);
			verse::transform_component* TransformComponent = NewObject<verse::transform_component>(Entity, NAME_None, RF_Transient);
			MeshComponent = NewObject<verse::mesh_component>(Entity, NAME_None, RF_Transient);
			verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
			MeshAsset->SetAssetPath(Cube->GetPathName());
			MeshComponent->Mesh.Init(MeshAsset, MeshComponent);

			TArray<TNotNull<verse::component*>, TInlineAllocator<3>> Components;
			Components.Add(TransformComponent);
			Components.Add(MeshComponent);
			if (bWithRigidBodyComponent)
			{
				Components.Add(NewObject<verse::rigid_body_component>(Entity, NAME_None, RF_Transient));
			}
			Entity->AddComponentsNative(Components);

			FEntityAutomationAccess::NotifyInitialize(Entity, World);
		}

		/** Subscribes a Verse listener to the component's CollisionEvent, as a script waiting for its contacts does. */
		void SubscribeToCollisionEvent()
		{
			// Without an active content scope the subscription is dropped.
			verse::FTransientContentScopeGuard ContentScopeGuard(Entity);
			CollisionEventSink.Reset(NewObject<verse::skeletal_animation_test_event_sink>());
			CollisionEventSink->SubscribeTo(verse::FExecutionContext::GetActiveContext(), FMeshComponentCollisionEventAccess::GetCollisionEvent(*MeshComponent));
		}

		void AddToScene()
		{
			FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
			TickWorld(1);
		}

		void TickWorld(int32 NumFrames)
		{
			for (int32 Frame = 0; Frame < NumFrames; ++Frame)
			{
				// Tick functions run at most once per GFrameCounter, and the ExecutionManager and the end-of-frame render
				// proxy updates hang off the engine loop, which a test world never reaches.
				++GFrameCounter;
				World->Tick(LEVELTICK_All, 0.016f);
				FExecutionManager::Get().Execute();
				World->SendAllEndOfFrameUpdates();
			}
		}

		/** Registers a recording physics implementation for the given asset class, counting what it creates. */
		void RegisterTestFactory(FName InAssetClassName)
		{
			verse::mesh_component::RegisterDefaultPhysicsImplementation(InAssetClassName, [this](verse::mesh_component& Owner) -> TUniquePtr<FMeshEntityComponentPhysicsImpl>
			{
				++NumTestImplsCreated;
				return MakeUnique<FTestPhysicsImpl>(Owner, PhysicsLog);
			});
			RegisteredFactoryClassName = InAssetClassName;
		}

		/** Registers the recording implementation for static meshes, which register no physics implementation of their own. */
		void RegisterTestFactoryForStaticMeshes()
		{
			RegisterTestFactory(UStaticMesh::StaticClass()->GetFName());
		}

		void Reinitialize()
		{
			FEntityAutomationAccess::NotifyUninitialize(Entity, World);
			FEntityAutomationAccess::NotifyInitialize(Entity, World);
		}

		/** Initializes an entity with the recording implementation and adds it to the scene, leaving the log holding what that did. */
		void MakeEntityInSceneWithTestPhysics()
		{
			RegisterTestFactoryForStaticMeshes();
			MakeInitializedEntity();
			AddToScene();
		}
	END_DEFINE_SPEC(FMeshComponentPhysicsImplSpec)

	void FMeshComponentPhysicsImplSpec::Define()
	{
		BeforeEach([this]()
		{
			// These specs check the static mesh implementation, which a mesh_component only gets with Mass rendering off.
			MassRenderingCVar = MakeUnique<FScopedCVar<bool>>(UE::SceneGraphConfig::MassRenderingEnabledCVarName, false);
			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Game);
			World = TestContext->TestWorld;
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			NumTestImplsCreated = 0;
			PhysicsLog.Reset();
		});

		AfterEach([this]()
		{
			// Unregistered even after a failed expectation, so no other spec sees static meshes with the test physics.
			if (!RegisteredFactoryClassName.IsNone())
			{
				verse::mesh_component::UnregisterDefaultPhysicsImplementation(RegisteredFactoryClassName);
				RegisteredFactoryClassName = NAME_None;
			}
			CollisionEventSink.Reset();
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

		Describe("Selection", [this]()
		{
			It("PicksUpAFactoryRegisteredAfterTheComponentFellBackToItsRigidBody", [this]()
			{
				MakeInitializedEntity();
				ENTITY_TEST_NOT_NULL(TEXT("The component fell back to its rigid body"), MeshComponent->GetVerseRigidBody());

				RegisterTestFactoryForStaticMeshes();
				Reinitialize();
				ENTITY_TEST_EQUAL(TEXT("Re-initializing uses the factory registered after the first initialization"), NumTestImplsCreated, 1);

				Reinitialize();
				ENTITY_TEST_EQUAL(TEXT("Re-initializing again keeps the implementation the factory created"), NumTestImplsCreated, 1);
			});

			It("IgnoresAFactoryRegisteredForAnotherAssetClass", [this]()
			{
				RegisterTestFactory(TEXT("NotAMeshAssetClass"));
				MakeInitializedEntity();
				ENTITY_TEST_EQUAL(TEXT("Only a factory for the component's asset class is used"), NumTestImplsCreated, 0);
				ENTITY_TEST_NOT_NULL(TEXT("The component drives its rigid body"), MeshComponent->GetVerseRigidBody());
			});

			It("FallsBackToTheRigidBodyWhenTheFactoryIsUnregistered", [this]()
			{
				RegisterTestFactoryForStaticMeshes();
				MakeInitializedEntity();
				ENTITY_TEST_EQUAL(TEXT("The factory's implementation was created"), NumTestImplsCreated, 1);
				verse::mesh_component::UnregisterDefaultPhysicsImplementation(RegisteredFactoryClassName);
				RegisteredFactoryClassName = NAME_None;

				Reinitialize();
				AddToScene();
				MeshComponent->Disable();
				MeshComponent->Enable();
				ENTITY_TEST_EQUAL(TEXT("The unregistered implementation no longer hears about the component"), PhysicsLog.Num(), 0);
				ENTITY_TEST_EQUAL(TEXT("No new implementation was created"), NumTestImplsCreated, 1);
				ENTITY_TEST_NOT_NULL(TEXT("The component drives its rigid body again"), MeshComponent->GetVerseRigidBody());
			});
		});

		Describe("Lifecycle", [this]()
		{
			It("EntersThePhysicsSceneAfterRenderingWhenAddedToTheScene", [this]()
			{
				MakeEntityInSceneWithTestPhysics();
				ENTITY_TEST_EQUAL(TEXT("One entry, with the render implementation already in the world"), PhysicsLog.Num(), 1);
				ENTITY_TEST_EQUAL(TEXT("Entry"), PhysicsLog[0], FString(TEXT("Add(render=1)")));
			});

			It("LeavesThePhysicsSceneBeforeRenderingWhenDisabled", [this]()
			{
				MakeEntityInSceneWithTestPhysics();
				PhysicsLog.Reset();

				MeshComponent->Disable();
				ENTITY_TEST_EQUAL(TEXT("One entry, with the render implementation still in the world"), PhysicsLog.Num(), 1);
				ENTITY_TEST_EQUAL(TEXT("Entry"), PhysicsLog[0], FString(TEXT("Remove(render=1)")));
			});

			It("EntersThePhysicsSceneAfterRenderingWhenEnabledAgain", [this]()
			{
				MakeEntityInSceneWithTestPhysics();
				MeshComponent->Disable();
				PhysicsLog.Reset();

				MeshComponent->Enable();
				ENTITY_TEST_EQUAL(TEXT("One entry, with the render implementation back in the world"), PhysicsLog.Num(), 1);
				ENTITY_TEST_EQUAL(TEXT("Entry"), PhysicsLog[0], FString(TEXT("Add(render=1)")));
			});

			It("LeavesThePhysicsSceneBeforeRenderingWhenRemovedFromTheScene", [this]()
			{
				MakeEntityInSceneWithTestPhysics();
				PhysicsLog.Reset();

				FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
				ENTITY_TEST_EQUAL(TEXT("One entry, with the render implementation still in the world"), PhysicsLog.Num(), 1);
				ENTITY_TEST_EQUAL(TEXT("Entry"), PhysicsLog[0], FString(TEXT("Remove(render=1)")));
			});

			It("EntersThePhysicsSceneWhileRenderingIsCulledByTheDetailMode", [this]()
			{
				WorldDetailModeCVar = MakeUnique<FScopedCVar<int32>>(TEXT("r.DetailMode"), 0);
				RegisterTestFactoryForStaticMeshes();
				MakeInitializedEntity();
				MeshComponent->SetDetailMode(Edetail_mode::Epic);
				AddToScene();

				ENTITY_TEST_EQUAL(TEXT("One entry, with the render implementation out of the world"), PhysicsLog.Num(), 1);
				ENTITY_TEST_EQUAL(TEXT("Entry"), PhysicsLog[0], FString(TEXT("Add(render=0)")));
			});

			It("StaysInThePhysicsSceneWhenTheDetailModeCullsRendering", [this]()
			{
				WorldDetailModeCVar = MakeUnique<FScopedCVar<int32>>(TEXT("r.DetailMode"), 0);
				MakeEntityInSceneWithTestPhysics();
				PhysicsLog.Reset();

				MeshComponent->SetDetailMode(Edetail_mode::Epic);
				ENTITY_TEST_EQUAL(TEXT("Culling rendering does not touch the physics scene"), PhysicsLog.Num(), 0);
			});
		});

		Describe("Forwarding", [this]()
		{
			It("AppliesTheCollisionSettings", [this]()
			{
				MakeEntityInSceneWithTestPhysics();
				PhysicsLog.Reset();

				MeshComponent->SetCollidable(Eaccessor{}, false);
				MeshComponent->SetQueryable(Eaccessor{}, false);
				MeshComponent->SetCollidable(Eaccessor{}, false);
				ENTITY_TEST_EQUAL(TEXT("Each change reaches the implementation once"), PhysicsLog.Num(), 2);
				ENTITY_TEST_EQUAL(TEXT("Collidable"), PhysicsLog[0], FString(TEXT("Collidable=0")));
				ENTITY_TEST_EQUAL(TEXT("Queryable"), PhysicsLog[1], FString(TEXT("Queryable=0")));
			});

			It("AppliesTheReplicatedCollisionSettings", [this]()
			{
				MakeEntityInSceneWithTestPhysics();
				PhysicsLog.Reset();

				// The receiving side of replication: the field already holds the new value when its RepNotify runs.
				FEntityTestHelpers::SetReplicatedLogicField(*this, MeshComponent, TEXT("CollidableInternal"), false);
				FEntityTestHelpers::NotifyReplicatedLogicField(*this, MeshComponent, TEXT("CollidableInternal"));
				FEntityTestHelpers::SetReplicatedLogicField(*this, MeshComponent, TEXT("QueryableInternal"), false);
				FEntityTestHelpers::NotifyReplicatedLogicField(*this, MeshComponent, TEXT("QueryableInternal"));
				ENTITY_TEST_EQUAL(TEXT("Each notification reaches the implementation once"), PhysicsLog.Num(), 2);
				ENTITY_TEST_EQUAL(TEXT("Collidable"), PhysicsLog[0], FString(TEXT("Collidable=0")));
				ENTITY_TEST_EQUAL(TEXT("Queryable"), PhysicsLog[1], FString(TEXT("Queryable=0")));
			});

			It("AppliesTheNavigationSetting", [this]()
			{
#if WITH_SERVER_CODE
				MakeEntityInSceneWithTestPhysics();
				PhysicsLog.Reset();

				MeshComponent->SetCanAffectNavigation(Eaccessor{}, false);
				MeshComponent->SetCanAffectNavigation(Eaccessor{}, false);
				ENTITY_TEST_EQUAL(TEXT("The change reaches the implementation once"), PhysicsLog.Num(), 1);
				ENTITY_TEST_EQUAL(TEXT("Navigation"), PhysicsLog[0], FString(TEXT("Navigation=0")));
#else
				AddInfo(TEXT("Skipped: CanAffectNavigation has no setter in builds without server code"));
#endif // WITH_SERVER_CODE
			});

			It("ResolvesPhysicsObjectOwnersThroughTheImplementation", [this]()
			{
				MakeEntityInSceneWithTestPhysics();
				PhysicsLog.Reset();

				const IPhysicsBodyInstanceOwner* Owner = MeshComponent->ResolvePhysicsBodyInstanceOwner(Chaos::FConstPhysicsObjectHandle());
				ENTITY_TEST_EQUAL(TEXT("The implementation was asked"), PhysicsLog.Num(), 1);
				ENTITY_TEST_EQUAL(TEXT("Entry"), PhysicsLog[0], FString(TEXT("Resolve")));
				ENTITY_TEST_NULL(TEXT("The implementation's answer is final: the rigid body it keeps out of the scene does not stand in for it"), Owner);
			});
		});

		Describe("RigidBody", [this]()
		{
			It("HandsOutNoVerseRigidBodyThatTheImplementationKeepsOutOfTheScene", [this]()
			{
				MakeEntityInSceneWithTestPhysics();
				ENTITY_TEST_NULL(TEXT("No Verse rigid body stands for physics the component does not drive through it"), MeshComponent->GetVerseRigidBody());
				ENTITY_TEST_TRUE(TEXT("GetRigidBody still returns the rigid_body Verse expects"), MeshComponent->GetRigidBody().IsInitialized());
			});

			It("WarnsThatTheRigidBodyComponentOfItsEntityCannotDriveIt", [this]()
			{
				RegisterTestFactoryForStaticMeshes();
				MakeInitializedEntity(/*bWithRigidBodyComponent=*/true);
				AddExpectedMessage(TEXT("is not driven by the rigid_body_component of its entity"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
				AddToScene();
				FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
				Reinitialize();
				AddToScene();
			});
		});

		Describe("CollisionEvents", [this]()
		{
			It("WarnsASubscriberOnceThatThePhysicsRaisesNone", [this]()
			{
				MakeEntityInSceneWithTestPhysics();
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);
				AddExpectedMessage(TEXT("never raises CollisionEnteredEvent"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
				SubscribeToCollisionEvent();
				SubscribeToCollisionEvent();
				FEntityAutomationAccess::NotifyEndSimulation(Entity);
			});
		});
	}
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
