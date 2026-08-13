// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraphPhysicsTests.h"
#include "EntityTestUtils.h"
#include "Misc/AutomationTest.h"
#include "EntityVerseEngineSubsystem.h"
#include "Modules/ModuleManager.h"
#include "Templates/Function.h"
#include "Tests/EnsureScope.h"
#include "Tests/NetTestHelpers.h"
#include "Utils/ContentScopeRepository.h"
#include "VerseEvent.h"
#include "VersePredicts.h"
#include "VerseString.h"
#include "VerseVM/VVMExecutionContext.h"
#include "VerseVM/VVMNames.h"
#include "Chaos/ChaosScene.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"

#include "Component.h"
#include "Entity.h"
#include "EntityMassHelper.h"
#include "HasCollisionInterface.h"
#include "HasDynamicsInterface.h"
#include "HasUEPhysicsProperties.h"
#include "Mass/EntityView.h"
#include "MeshEntityComponent.h"
#include "MeshPart.h"
#include "Physics/MassEnginePhysicsFragments.h"
#include "Physics/VerseRigidBody.h"
#include "ReplicationEntityComponent.h"
#include "TransformEntityComponent.h"

#include "EntityTestSuite.TestPhysicsHook.test_physics_result.gen.ipp"
#include "EntityTestSuite.TestPhysicsHook.test_physics_component.gen.ipp"
#include "EntityTestSuite.TestPhysicsHook.test_physics_predicts_component.gen.ipp"
#include "EntityTestSuite.TestPhysicsHook.test_physics_sphere_part.gen.ipp"
#include "EntityTestSuite.TestPhysicsHook.test_physics_sphere_mesh_component.gen.ipp"
#include "EntityTestSuite.TestPhysicsHook.test_physics_cube_part.gen.ipp"
#include "EntityTestSuite.TestPhysicsHook.test_physics_cube_mesh_component.gen.ipp"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{

	// Wrapper for TestPhysTask to break on the test that failed
#define TEST_PHYS_TASK(Task, Timeout) if(!TestPhysTask(Task, Timeout)) { UE_DEBUG_BREAK(); }
#define SERVER_SCOPE() UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ServerSimulationEntity); \
	UWorld* PrevWorld = GWorld; \
	GWorld = TestWorld->Server.GetWorld(); \
	ON_SCOPE_EXIT{ GWorld = PrevWorld; }; 
#define CLIENT_SCOPE() UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ClientSimulationEntity); \
	UWorld* PrevWorld = GWorld; \
	GWorld = TestWorld->Clients[0].GetWorld(); \
	ON_SCOPE_EXIT{ GWorld = PrevWorld; }; 

	BEGIN_DEFINE_SPEC(FSceneGraphPhysics, "SceneGraph.Physics.Editor", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
	struct FTestEntity
	{
		verse::entity* Entity = nullptr;
		verse::replication_component* ReplicationComponent = nullptr;
	};

	FSetupEntityNetTests SetupNetTests;

	FTestEntity ServerEntity;
	FTestEntity ClientEntity;
	uint32 ClientId = 0;
	TSharedPtr<UE::Net::FTestWorlds> TestWorld;

	UE::Net::FTestWorldInstance::FContext ServerContext;
	UE::Net::FTestWorldInstance::FContext ClientContext;

	verse::simulation_entity* ServerSimulationEntity = nullptr;
	verse::simulation_entity* ClientSimulationEntity = nullptr;

	verse::test_physics_component* ServerTestPhysicsComponent = nullptr;
	verse::test_physics_component* ClientTestPhysicsComponent = nullptr;

	// Swallows the replication_component ensure that detects that a replicated physics_scene_component cannot be added to an entity
	//TODO: Must be removed when UE-385708 is fixed
	TUniquePtr<FEnsureScope> ExpectedEnsureScope;

	// Tick TestWorld and <predicts>
	void PredictsTickAll(int32 NumTicks = 1)
	{
		TestWorld->PreTickAllDelegate.Broadcast();

		for (int32 i = 0; i < NumTicks; ++i)
		{
			FTSTicker::GetCoreTicker().Tick(TestWorld->GetTickDeltaSeconds()); // Required to tick the predicts module
			TestWorld->TickServer();
			TestWorld->TickClients();
			GFrameCounter++;
		}
	}

	// Keep ticking the world until a task is completed, or timeout. Returns false if the task timed out. 
	bool AwaitPhysTask(const FVerseTask& Task, const float TimeoutSeconds)
	{
		// Suppress messages that we may encounter to keep the test green even if there's a warning or error.
		AddExpectedMessagePlain("already exist on this entity", EAutomationExpectedMessageFlags::Contains, -1);

		float TestDuration = 0.0f;
		bool bTimedOut = TestDuration > TimeoutSeconds;
		while (!Task.Completed() && !bTimedOut)
		{
			bTimedOut = TestDuration > TimeoutSeconds;
			TestWorld->TickAll(1);
			TestDuration += TestWorld->GetTickDeltaSeconds();
		}
		FString ErrorStr = FString::Printf(TEXT("Task \"%s\" timed out"), *GetTestFullName());
		TestAndLog(ErrorStr, !bTimedOut);
		return !bTimedOut;
	}

	// Given a task, run it with a timeout. Returns true if the task succeeded. 
	bool TestPhysTask(FVerseTask& Task, const float TimeoutSeconds)
	{
		if (!AwaitPhysTask(Task, TimeoutSeconds))
		{
			return false;
		}

		return TestPhysResult(*Task.GetResult<TNonNullPtr<verse::test_physics_result>>());
	}

	// Given a result of a physics task, test that the result was a success, logging success info if available. Returns true if the result was a success. 
	bool TestPhysResult(const verse::test_physics_result& Result)
	{
		bool bSuccess = Result.Success.Get();
		FString WhatStr = VerseStringToFString(Result.What.Get());
		FString ErrorStr = FString::Printf(TEXT("Task \"%s\" failed: %s"), *GetTestFullName(), *WhatStr);
		if (TestAndLog(ErrorStr, bSuccess) && !WhatStr.IsEmpty())
		{
			FString InfoStr = FString::Printf(TEXT("Info: %s"), *WhatStr);
			FAutomationTestFramework::Get().GetCurrentTest()->AddInfo(InfoStr);
		}
		return bSuccess;
	}


	// Run replication tests on a particular property of a mesh part
	template <typename TInterface, typename TValue>
	void TestPropertyReplicationInternal(
		const TArray<TValue>& TestValues,
		TFunction<EVerseNativeCallResult(TInterface&, TValue&)> Getter,
		TFunction<void(TInterface&, const TValue&)> Setter,
		TFunction<bool(const TValue&, const TValue&)> Compare)
	{
		verse::entity* ServerSphereEntity = nullptr;
		verse::entity* ClientSphereEntity = nullptr;
		verse::test_physics_sphere_mesh_component* ServerSphereMesh = nullptr;
		verse::test_physics_sphere_mesh_component* ClientSphereMesh = nullptr;

		{
			SERVER_SCOPE();
			auto SphereScale = TOptional<FVVector3>();
			auto SphereTranslation = FVVector3{ 0.0, 0.0, 0.0 };
			// Initialize the sphere entity with a replication_component on the server
			ServerSphereEntity = NewObject<verse::entity>(ServerContext.World);
			ASimulationEntity::GetRootSimulationEntity(ServerContext.World)->AddEntitiesNative({ ServerSphereEntity });
			ServerSphereEntity->CreateComponentNative<verse::replication_component>();
		}

		TestWorld->TickAll();

		// Because of how component initialization works in the test framework, we have to add the
		// mesh component on the server AND the client to associate them with each other for replication.
		// The next two scopes add the sphere mesh component to both.

		{
			SERVER_SCOPE();
			ServerSphereMesh = ServerSphereEntity->CreateComponentNative<verse::test_physics_sphere_mesh_component>();
		}

		{
			CLIENT_SCOPE();
			ClientSphereEntity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerSphereEntity, ClientId));
			ENTITY_TEST_NOT_NULL(TEXT("Unable to find sphere entity on client"), ClientSphereEntity);
			ClientSphereMesh = ClientSphereEntity->CreateComponentNative<verse::test_physics_sphere_mesh_component>();
			ENTITY_TEST_TRUE(TEXT("Entity is not initialized on client"), FEntityAutomationAccess::GetNotificationState(ClientSphereEntity) >= EEntityNotificationState::Initialized)
			ENTITY_TEST_TRUE(TEXT("Sphere is not initialized on client"), FComponentAutomationAccess::GetNotificationState(ClientSphereMesh) >= EEntityNotificationState::Initialized)
		}

		TestWorld->TickAll();

		// make sure the server and client start with the same value
		{
			TValue ServerValue;
			EVerseNativeCallResult ServerCallResult;
			{
				SERVER_SCOPE();
				ENTITY_TEST_TRUE(TEXT("Mesh part is missing the interface that we're testing"), ServerSphereMesh->Body->GetClass()->ImplementsInterface(TInterface::StaticClassType::StaticClass()));
				TInterface Interface = *TInterfaceInstance<TInterface>(ServerSphereMesh->Body);
				ServerCallResult = Getter(Interface, ServerValue);
				ENTITY_TEST_TRUE(TEXT("Native function call result invalid on server"), ServerCallResult == EVerseNativeCallResult::Valid);
			}

			TValue ClientValue;
			EVerseNativeCallResult ClientCallResult;
			{
				CLIENT_SCOPE();
				ENTITY_TEST_TRUE(TEXT("Mesh part is missing the interface that we're testing"), ClientSphereMesh->Body->GetClass()->ImplementsInterface(TInterface::StaticClassType::StaticClass()));
				TInterface Interface = *TInterfaceInstance<TInterface>(ClientSphereMesh->Body);
				ClientCallResult = Getter(Interface, ClientValue);
				ENTITY_TEST_TRUE(TEXT("Native function call result invalid on client"), ClientCallResult == EVerseNativeCallResult::Valid);
			}

			if (ServerCallResult == EVerseNativeCallResult::Valid &&
				ClientCallResult == EVerseNativeCallResult::Valid)
			{
				ENTITY_TEST_TRUE(TEXT("Server and client were initialized with different values"), Compare(ServerValue, ClientValue));
			}
		}

		// For each test value, set the value on the server, tick the world, and check the value on the client
		for (const TValue& TestValue : TestValues)
		{
			{
				SERVER_SCOPE();
				ENTITY_TEST_TRUE(TEXT("Mesh part is missing the interface that we're testing"), ServerSphereMesh->Body->GetClass()->ImplementsInterface(TInterface::StaticClassType::StaticClass()));
				TInterface Interface = *TInterfaceInstance<TInterface>(ServerSphereMesh->Body);
				Setter(Interface, TestValue);
				TValue OutValue;
				const EVerseNativeCallResult NativeCallResult = Getter(Interface, OutValue);
				ENTITY_TEST_TRUE(TEXT("Native function call result invalid on server"), NativeCallResult == EVerseNativeCallResult::Valid);
				ENTITY_TEST_TRUE(TEXT("Server couldn't set value"), Compare(OutValue, TestValue));
			}

			TestWorld->TickAll();

			{
				CLIENT_SCOPE();
				ENTITY_TEST_TRUE(TEXT("Mesh part is missing the interface that we're testing"), ClientSphereMesh->Body->GetClass()->ImplementsInterface(TInterface::StaticClassType::StaticClass()));
				TInterface Interface = *TInterfaceInstance<TInterface>(ClientSphereMesh->Body);
				TValue OutValue;
				const EVerseNativeCallResult NativeCallResult = Getter(Interface, OutValue);
				ENTITY_TEST_TRUE(TEXT("Native function call result invalid on client"), NativeCallResult == EVerseNativeCallResult::Valid);
				ENTITY_TEST_TRUE(TEXT("Client didn't see replicated value"), Compare(OutValue, TestValue));
			}
		}
	}

	// Run replication tests on a particular property of a mesh part.
	// This variant compiles for properties whose getter function returns the value (simple types like int, bool, float)
	template <typename TInterface, typename TValue>
	void TestPropertyReplication(
		const TArray<TValue>& TestValues,
		TIfNoRuntimeError<TValue>(TInterface::*Getter)(verse::FExecutionContext),
		void(TInterface::*Setter)(verse::FExecutionContext, TValue),
		TFunction<bool(const TValue&, const TValue&)> Compare = [](const TValue& A, const TValue& B) { return A == B; })
	{
		TestPropertyReplicationInternal<TInterface, TValue>(TestValues,
			[&Getter](TInterface& Interface, TValue& OutValue) -> EVerseNativeCallResult
			{
				const auto ValueIfNoRuntimeError = (Interface.*Getter)(verse::FExecutionContext::GetActiveContext());
				if (ValueIfNoRuntimeError.GetNativeCallResult() == EVerseNativeCallResult::Valid)
				{
					OutValue = ValueIfNoRuntimeError.GetValue();
				}
				return ValueIfNoRuntimeError.GetNativeCallResult();
			},
			[&Setter](TInterface& Interface, const TValue& InValue) -> void { (Interface.*Setter)(verse::FExecutionContext::GetActiveContext(), InValue); },
			Compare
		);
	}

	// Run replication tests on a particular property of a mesh part
	// This variant compiles for properties whose getter function takes a reference to an output buffer (more complex types like structs)
	template <typename TInterface, typename TValue>
	void TestPropertyReplication(
		const TArray<TValue>& TestValues,
		EVerseNativeCallResult(TInterface::* Getter)(verse::FExecutionContext, TValue&),
		void(TInterface::* Setter)(verse::FExecutionContext, const TValue&),
		TFunction<bool(const TValue&, const TValue&)> Compare = [](const TValue& A, const TValue& B) { return A == B; })
	{
		TestPropertyReplicationInternal<TInterface, TValue>(TestValues,
			[&Getter](TInterface& Interface, TValue& OutValue) -> EVerseNativeCallResult { return (Interface.*Getter)(verse::FExecutionContext::GetActiveContext(), OutValue); },
			[&Setter](TInterface& Interface, const TValue& InValue) -> void { (Interface.*Setter)(verse::FExecutionContext::GetActiveContext(), InValue); },
			Compare
		);
	}

	// Log error ErrorStr if bExpression is false. Returns bExpression.
	bool TestAndLog(const FString& ErrorStr, bool bExpression)
	{
		if (!FEntityTestHelpers::ShouldDebugBreakAndReturnOnFailure())
		{
			TestTrue(ErrorStr, bExpression);
		}
		else
		{
			if (!bExpression)
			{
				FAutomationTestFramework::Get().GetCurrentTest()->AddError(ErrorStr);
			}
		}
		return bExpression;
	}

	// Spawns a sphere with a mesh_component through the Verse test hook. Returns null and logs if Init_Sphere
	// reports a runtime error. Must be called inside a SERVER_SCOPE(), and assumes BeforeEach succeeded.
	verse::test_physics_sphere_mesh_component* SpawnServerSphere()
	{
		auto SphereContent = ServerTestPhysicsComponent->Init_Sphere(
			verse::FExecutionContext::GetActiveContext(), ServerSimulationEntity, FVVector3{ 0.0, 0.0, 0.0 }, TOptional<FVVector3>());

		if (!TestAndLog(TEXT("Init_Sphere reported a runtime error"), SphereContent.IsSet()))
		{
			return nullptr;
		}

		return SphereContent->Get();
	}

	// Reads bCanAffectNavigation off the entity's Mass collision settings fragment, which is what navigation
	// relevance is evaluated against. Unset when the entity has no such fragment.
	TOptional<bool> GetFragmentCanAffectNavigation(const verse::mesh_component* MeshComponent)
	{
		const verse::entity* Entity = MeshComponent ? MeshComponent->GetEntity() : nullptr;
		if (!Entity)
		{
			return TOptional<bool>();
		}

		// Re-authoring the fragment changes the archetype, which invalidates any earlier view, so the view is
		// always fetched fresh here rather than cached by the caller.
		const FMassEntityView EntityView = UE::SceneGraphAPI::Mass::GetEntityView(Entity);
		if (!EntityView.IsValid())
		{
			return TOptional<bool>();
		}

		if (const FMassPhysicsCollisionSettingsFragment* Fragment = EntityView.GetConstSharedFragmentDataPtr<FMassPhysicsCollisionSettingsFragment>())
		{
			return Fragment->bCanAffectNavigation;
		}

		return TOptional<bool>();
	}
	END_DEFINE_SPEC(FSceneGraphPhysics);

	void FSceneGraphPhysics::Define()
	{
		BeforeEach([this]()
			{
				AddExpectedErrorPlain(TEXT("ClientSetViewTarget"), EAutomationExpectedErrorFlags::Contains, -1);
				AddExpectedErrorPlain(TEXT("GameplayCueNotify"), EAutomationExpectedErrorFlags::Contains, -1);
				AddExpectedErrorPlain(TEXT("If polymorphic types are registered"), EAutomationExpectedErrorFlags::Contains, -1);

				// Swallows the replication_component ensure that detects that a replicated physics_scene_component cannot be added to an entity
				//TODO: Must be removed when UE-385708 is fixed
				AddExpectedErrorPlain(TEXT("RegisterComponentsToEntity failed to add"), EAutomationExpectedErrorFlags::Contains, -1);
				ExpectedEnsureScope = MakeUnique<FEnsureScope>([](const FEnsureHandlerArgs& Args)
					{
						return Args.Message != nullptr && FCString::Strstr(Args.Message, TEXT("Could not add components to entity")) != nullptr;
					});

				SetupNetTests.SetReplicationSystem(EReplicationSystem::Iris);
				SetupNetTests.BeforeEach();

				// Set up server World
				TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>();
				UE::Net::FTestWorlds* TestPtr = TestWorld.Get();
				SetupNetTests.OnTestWorldCreated(*TestPtr);

				// Connect a client
				TestWorld->CreateAndConnectClient();

				ServerContext = TestWorld->Server.GetTestContext();
				ClientContext = TestWorld->Clients[ClientId].GetTestContext();

				ServerSimulationEntity = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
				ClientSimulationEntity = ASimulationEntity::GetRootSimulationEntity(ClientContext.World);

				// Startup server entity
				{
					ServerEntity.Entity = NewObject<verse::entity>(ServerContext.World);
					ENTITY_TEST_NOT_NULL(TEXT("Unable to create server entity"), ServerEntity.Entity);

					ServerSimulationEntity->AddEntitiesNative({ ServerEntity.Entity });

					ServerEntity.ReplicationComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(ServerEntity.Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Unable to create replication component on the server entity"), ServerEntity.ReplicationComponent);

					// Create hooks for running physics tests through Verse
					ServerTestPhysicsComponent = FEntityAutomationAccess::CreateComponent<verse::test_physics_component>(ServerEntity.Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Failed to create test physics component on server"), ServerTestPhysicsComponent);
				}

				PredictsTickAll();

				// Instantiate the entity on the client
				{
					PredictsTickAll();

					ClientEntity.Entity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerEntity.Entity, ClientId));
					ENTITY_TEST_NOT_NULL(TEXT("Unable to create replication component and get the client entity"), ClientEntity.Entity);

					ClientEntity.ReplicationComponent = ClientEntity.Entity->GetComponentByType<verse::replication_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Unable to get the replication component on the client entity"), ClientEntity.ReplicationComponent);

					ClientTestPhysicsComponent = ClientEntity.Entity->GetComponentByType<verse::test_physics_component>();
					ENTITY_TEST_NOT_NULL(TEXT("Unable to get the test physics component on client"), ClientTestPhysicsComponent);
				}
			});

		AfterEach([this]()
			{
				if (ServerEntity.Entity)
				{
					ServerEntity.Entity->RemoveFromParent();
					FEntityTestHelpers::RemoveTedsEntityData(ServerEntity.Entity);
					ServerEntity = {};
				}

				if (TestWorld.Get())
				{
					PredictsTickAll();
				}

				ClientEntity = {};
				TestWorld = nullptr;
				SetupNetTests.AfterEach();

				IVersePredictsModule* Predicts;
				Predicts = &IVersePredictsModule::Get();
				Predicts->ResetAllDataAndCallbacks();

				ExpectedEnsureScope.Reset();
			});

		Describe("has_dynamics", [this]()
			{
				It("SetDynamic", [this]()
					{
						{
							SERVER_SCOPE();

							FVerseTask Task = ServerTestPhysicsComponent->Test_SetDynamic(verse::FExecutionContext::GetActiveContext());
							TEST_PHYS_TASK(Task, 3.0f);
						}
					});

				It("SetDynamicReplicates", [this](){
					TestPropertyReplication<verse::has_dynamics>(
						{ true, false },
						&verse::has_dynamics::GetDynamic,
						&verse::has_dynamics::SetDynamic);
					});

				// Disabled until networked motion is submitted
#if false
				It("MotionReplicates", [this]()
					{
						verse::entity* ServerSphereEntity = nullptr;
						verse::entity* ClientSphereEntity = nullptr;
						verse::test_physics_sphere_mesh_component* ServerSphereMesh = nullptr;
						verse::test_physics_sphere_mesh_component* ClientSphereMesh = nullptr;
						verse::transform_component* ServerSphereTransform = nullptr;
						verse::transform_component* ClientSphereTransform = nullptr;

						{
							SERVER_SCOPE();

							auto SphereScale = TOptional<FVVector3>();
							auto SphereTranslation = FVVector3{ 0.0, 0.0, 0.0 };
							auto SphereContent = ServerTestPhysicsComponent->Init_Sphere(verse::FExecutionContext::GetActiveContext(), ServerSimulationEntity, SphereTranslation, SphereScale);
							ENTITY_TEST_TRUE(TEXT("Init_Sphere runtime error"), SphereContent.IsSet());

							ServerSphereMesh = Cast<verse::test_physics_sphere_mesh_component>(SphereContent->Get());
							ENTITY_TEST_NOT_NULL(TEXT("Unable to create sphere mesh on server"), ServerSphereMesh);

							ServerSphereEntity = ServerSphereMesh->GetEntity();
							ENTITY_TEST_NOT_NULL(TEXT("Unable to create sphere entity on server"), ServerSphereEntity);

							ServerSphereTransform = ServerSphereEntity->GetComponentByType<verse::transform_component>();
							ENTITY_TEST_NOT_NULL(TEXT("Unable to get sphere transform on server"), ServerSphereTransform);
						}

						TestWorld->TickAll();

						{
							CLIENT_SCOPE();

							ClientSphereEntity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerSphereEntity, ClientId));
							ENTITY_TEST_NOT_NULL(TEXT("Unable to find sphere entity on client"), ClientSphereEntity);

							ClientSphereMesh = ClientSphereEntity->GetComponentByType<verse::test_physics_sphere_mesh_component>();
							ENTITY_TEST_NOT_NULL(TEXT("Unable to find sphere mesh on client"), ClientSphereMesh);

							ClientSphereTransform = ClientSphereEntity->GetComponentByType<verse::transform_component>();
							ENTITY_TEST_NOT_NULL(TEXT("Unable to get sphere transform on client"), ClientSphereTransform);
						}

						TestWorld->TickAll();

						{
							SERVER_SCOPE();

							TInterfaceInstance<verse::has_dynamics>(ServerSphereMesh->Body)->SetDynamic(verse::FExecutionContext::GetActiveContext(), true);
						}

						TestWorld->TickAll(5);

						auto ServerSphereStartTranslation = FVector{ 0.0, 0.0, 0.0 };
						auto ClientSphereStartTranslation = FVector{ 0.0, 0.0, 0.0 };
						auto ServerSphereTranslation = FVector{ 0.0, 0.0, 0.0 };
						auto ClientSphereTranslation = FVector{ 0.0, 0.0, 0.0 };
						auto ServerSphereVelocity = FVVector3{ 0.0, 0.0, 0.0 };
						auto ClientSphereVelocity = FVVector3{ 0.0, 0.0, 0.0 };

						{
							SERVER_SCOPE();

							auto GetVelocityResult = TInterfaceInstance<verse::has_dynamics>(ServerSphereMesh->Body)->GetLinearVelocity(verse::FExecutionContext::GetActiveContext(), ServerSphereVelocity);
							ServerSphereTranslation = ServerSphereTransform->GetGlobalFTransform().GetTranslation();

							ENTITY_TEST_TRUE(TEXT("Server didn't see ball fall"), ServerSphereTranslation != ServerSphereStartTranslation);
							ENTITY_TEST_TRUE(TEXT("Server GetLinearVelocity failed"), GetVelocityResult == EVerseNativeCallResult::Valid);
						}

						{
							CLIENT_SCOPE();

							auto GetVelocityResult = TInterfaceInstance<verse::has_dynamics>(ClientSphereMesh->Body)->GetLinearVelocity(verse::FExecutionContext::GetActiveContext(), ClientSphereVelocity);
							ClientSphereTranslation = ClientSphereTransform->GetGlobalFTransform().GetTranslation();

							ENTITY_TEST_TRUE(TEXT("Client didn't see ball fall"), ClientSphereTranslation != ClientSphereStartTranslation);
							ENTITY_TEST_TRUE(TEXT("Client GetLinearVelocity failed"), GetVelocityResult == EVerseNativeCallResult::Valid);
						}

						ENTITY_TEST_TRUE(TEXT(""), ServerSphereVelocity == ClientSphereVelocity);
						ENTITY_TEST_TRUE(TEXT(""), ServerSphereTranslation == ClientSphereTranslation);
					});
#endif

				It("ApplyLinearImpulse", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_ApplyLinearImpulse(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 1.0f);
					});

				It("LUF", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_LUF(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 40.0f);
					});
			});

		Describe("has_collision", [this]()
			{
				It("CollisionEvents", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_CollisionEvents(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 4.0f);
					});

				// These three had no spec entry, so they had never run in automation despite being
				// live tests. Their bodies wait on a cond_rest_timeout of 5s, hence the longer budgets.
				It("AssociationNOOP", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_AssociationNOOP(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 5.0f);
					});

				It("CollisionEventMeshPartFiltering", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_CollisionEventMeshPartFiltering(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 8.0f);
					});

				It("CollisionEventNOOP", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_CollisionEventNOOP(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 8.0f);
					});

				It("OverlapEnteredEventFires", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_OverlapEnteredEventFires(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 3.0f);
					});

				It("OverlapExitedEventFires", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_OverlapExitedEventFires(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 3.0f);
					});

				It("OverlapPerMeshPartScoping", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_OverlapPerMeshPartScoping(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 5.0f);
					});

				It("OverlapHitPayload", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_OverlapHitPayload(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 3.0f);
					});

				It("FindOverlapHits_MeshParts", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_FindOverlapHits_MeshParts(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 3.0f);
					});

				It("FindSweepHits_MeshParts", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_FindSweepHits_MeshParts(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 3.0f);
					});

				It("SourceMeshPart_UnsetForComponentQuery", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_SourceMeshPart_UnsetForComponentQuery(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 3.0f);
					});

				It("SourceMeshPart_SetForMeshPartOverlapEvent", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_SourceMeshPart_SetForMeshPartOverlapEvent(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 3.0f);
					});

				It("SourceMeshPart_SetForMeshPartCollisionEvent", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_SourceMeshPart_SetForMeshPartCollisionEvent(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 5.0f);
					});

				It("SourceMeshPart_UnsetForMeshComponentCollisionEvent", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_SourceMeshPart_UnsetForMeshComponentCollisionEvent(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 5.0f);
					});

				It("TargetMeshPart_UnsetForOverlapQuery", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_TargetMeshPart_UnsetForOverlapQuery(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 3.0f);
					});

				It("TargetMeshParts_MultipleHits", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_TargetMeshParts_MultipleHits(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 3.0f);
					});

				It("TargetMeshPart_CollisionExitIsPerPart", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_TargetMeshPart_CollisionExitIsPerPart(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 8.0f);
					});

				// has_collision_impl::AddReferencedObjects keeps the objects owned by a retained
				// overlap_hit alive by walking the struct's reflected properties, because the mesh_hit
				// members are generated private (__VerseOnly_) and unreachable from native code. That
				// only works if the VNI codegen actually reflects them, which nothing else checks - so
				// if this breaks, overlap exits start handing Verse collected objects and no test
				// notices. Pins the assumption rather than the GC behaviour.
				It("OverlapHitReflectsMeshHitProperties", [this]()
					{
						const UStruct* OverlapHitStruct = StaticStruct<verse::overlap_hit>();
						ENTITY_TEST_NOT_NULL(TEXT("overlap_hit has no reflected UStruct"), OverlapHitStruct);

						int32 NumMeshHitObjectProperties = 0;
						TStringBuilder<512> FoundProperties;
						for (const FProperty* Property = OverlapHitStruct->PropertyLink; Property != nullptr; Property = Property->PropertyLinkNext)
						{
							FoundProperties << Property->GetName() << TEXT(" ");
							if (Property->IsA<FObjectPropertyBase>() && Property->GetName().Contains(TEXT("MeshHit")))
							{
								++NumMeshHitObjectProperties;
							}
						}

						// SourceMeshHit and TargetMeshHit.
						TestEqual(*FString::Printf(TEXT("overlap_hit should reflect 2 mesh_hit object properties. Found: %s"), FoundProperties.ToString()), NumMeshHitObjectProperties, 2);
					});

				// With SceneGraph.GenerateMeshHits off, every end of every hit must share one mesh_hit and
				// allocate none once warm. A regression here is silent - a per-hit dummy behaves identically
				// and only costs allocations. Drives MakeCollisionExitHit directly: deterministic, no ticking.
				It("SharedMeshHitWhenGenerationDisabled", [this]()
					{
						SERVER_SCOPE();

						// mesh_hit is an opaque UObject handle natively, so the reflected property is the only way to
						// compare what two calls produced - see OverlapHitReflectsMeshHitProperties.
						TArray<const FObjectPropertyBase*> MeshHitProperties;
						const UStruct* CollisionHitStruct = StaticStruct<verse::collision_hit>();
						ENTITY_TEST_NOT_NULL(TEXT("collision_hit has no reflected UStruct"), CollisionHitStruct);
						for (const FProperty* Property = CollisionHitStruct->PropertyLink; Property != nullptr; Property = Property->PropertyLinkNext)
						{
							const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property);
							if (ObjectProperty != nullptr && Property->GetName().Contains(TEXT("MeshHit")))
							{
								MeshHitProperties.Add(ObjectProperty);
							}
						}
						ENTITY_TEST_TRUE(TEXT("collision_hit should reflect 2 mesh_hit object properties"), MeshHitProperties.Num() == 2);

						verse::transform_component* SourceComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::transform_component>(ServerEntity.Entity);
						ENTITY_TEST_NOT_NULL(TEXT("Unable to create source transform_component"), SourceComponent);
						verse::component* TargetComponent = ServerEntity.ReplicationComponent;
						ENTITY_TEST_NOT_NULL(TEXT("Unable to find target component"), TargetComponent);

						verse::mesh_hit_data TargetMeshHitData;
						TargetMeshHitData.HitEntity = ServerEntity.Entity;

						// Every distinct mesh_hit across N hits and both ends of each.
						auto GatherMeshHits = [&](int32 NumHits, TSet<UObject*>& OutDistinct)
						{
							for (int32 HitIndex = 0; HitIndex < NumHits; ++HitIndex)
							{
								TOptional<verse::collision_hit> Hit = verse::MakeCollisionExitHit(SourceComponent, TargetComponent, TargetMeshHitData);
								if (!Hit.IsSet())
								{
									AddError(TEXT("MakeCollisionExitHit returned nothing; the fixture is wrong, not the cvar"));
									return;
								}
								for (const FObjectPropertyBase* MeshHitProperty : MeshHitProperties)
								{
									OutDistinct.Add(MeshHitProperty->GetObjectPropertyValue_InContainer(&Hit.GetValue()));
								}
							}
						};

						IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.GenerateMeshHits"));
						ENTITY_TEST_NOT_NULL(TEXT("SceneGraph.GenerateMeshHits is not registered"), CVar);
						// SetWithCurrentPriority, not Set: SetByCode is discarded when the cvar was console-set
						// (-ExecCmds), and forcing ECVF_SetByConsole would leave it recorded that way for the rest
						// of the process. Writing at its existing priority always lands without moving that bar.
						const bool bPreviousValue = CVar->GetBool();
						ON_SCOPE_EXIT{ CVar->SetWithCurrentPriority(bPreviousValue); };

						// PropertyClass is the mesh_hit UClass, so counting instances needs no name lookup.
						UClass* MeshHitClass = MeshHitProperties[0]->PropertyClass;
						ENTITY_TEST_NOT_NULL(TEXT("mesh_hit property has no PropertyClass"), MeshHitClass);

						constexpr int32 NumHits = 8;

						CVar->SetWithCurrentPriority(false);

						// First batch also warms the dummy, which may or may not already exist depending on what ran
						// before. Counting from after it is what makes the steady-state claim order-independent.
						TSet<UObject*> SharedMeshHits;
						GatherMeshHits(NumHits, SharedMeshHits);

						TArray<UObject*> BeforeObjects;
						GetObjectsOfClass(MeshHitClass, BeforeObjects);
						GatherMeshHits(NumHits, SharedMeshHits);
						TArray<UObject*> AfterObjects;
						GetObjectsOfClass(MeshHitClass, AfterObjects);

						// Null-check first: GatherMeshHits does not filter, so an all-null set would also be one
						// entry and would pass the identity check for the wrong reason.
						TestFalse(TEXT("With generation off, the shared mesh_hit is not null"), SharedMeshHits.Contains(nullptr));
						TestEqual(TEXT("With generation off, every end of every hit shares one mesh_hit"), SharedMeshHits.Num(), 1);
						// The point of the cvar: steady state allocates nothing. A global count, so if it proves noisy -
						// other systems allocating, GC timing - drop it rather than weaken the identity check.
						TestEqual(TEXT("With generation off, no mesh_hit is allocated after the first"), AfterObjects.Num() - BeforeObjects.Num(), 0);

						// No forced-GC check: CollectGarbage in this scope trips "Assertion failed: IsValidId(Id)"
						// in CompactSet under any keep-flags - the entity registry cannot survive a collection
						// while the fixture still holds entities.

						// The inverse, so the test proves the gate does something rather than that the path is dead.
						CVar->SetWithCurrentPriority(true);
						TSet<UObject*> PerHitMeshHits;
						GatherMeshHits(NumHits, PerHitMeshHits);
						TestEqual(TEXT("With generation on, each end of each hit gets its own mesh_hit"), PerHitMeshHits.Num(), NumHits * MeshHitProperties.Num());
					});

				// Neither end of a hit has to be a mesh_component - see the note on the converters in
				// CollisionQuery.h. The mesh_part has_collision path used to drop those ends by requiring
				// Cast<mesh_component>; this pins the exit-builder contract, and MakeMeshHitData
				// behind it, so that cannot come back.
				//
				// In C++ rather than Verse because every physics fixture here is a mesh_component and
				// rigid_body_component exposes no collision surface to Verse, so no Verse test can
				// produce a non-mesh end.
				It("NonMeshEndsAreReported", [this]()
					{
						SERVER_SCOPE();

						verse::transform_component* SourceComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::transform_component>(ServerEntity.Entity);
						ENTITY_TEST_NOT_NULL(TEXT("Unable to create source transform_component"), SourceComponent);

						verse::component* TargetComponent = ServerEntity.ReplicationComponent;
						ENTITY_TEST_NOT_NULL(TEXT("Unable to find target component"), TargetComponent);

						// What a non-mesh end records: the entity, with mesh and mesh_part unset.
						verse::mesh_hit_data TargetMeshHitData;
						TargetMeshHitData.HitEntity = ServerEntity.Entity;

						TOptional<verse::collision_hit> ExitHit = verse::MakeCollisionExitHit(SourceComponent, TargetComponent, TargetMeshHitData);

						// Comes back unset if either end is required to be a mesh.
						TestTrue(TEXT("A collision exit between two non-mesh components should be reported"), ExitHit.IsSet());
						if (ExitHit.IsSet())
						{
							TestTrue(TEXT("Exit hit should name the source component"), ExitHit->CollisionVolumes.SourceComponent.IsInitialized() && (ExitHit->CollisionVolumes.SourceComponent.Get() == SourceComponent));
							TestTrue(TEXT("Exit hit should name the target component"), ExitHit->CollisionVolumes.TargetComponent.IsInitialized() && (ExitHit->CollisionVolumes.TargetComponent.Get() == TargetComponent));
							TestEqual(TEXT("A collision exit carries no contact points"), ExitHit->ContactPoints.Num(), 0);
						}
					});

				It("SetCollidableReplicates", [this]() {
					TestPropertyReplication<verse::has_collision>(
						{ true, false },
						&verse::has_collision::GetCollidable,
						&verse::has_collision::SetCollidable);
					});

				It("SetCollisionMaterialReplicates", [this]()
					{

						const verse::collision_material TestCollisionMaterial(/*StaticFriction=*/ 111.f, /*DynamicFriction=*/ 222.f, /*Restitution=*/ 333.f);

						TestPropertyReplication<verse::has_collision, verse::collision_material>(
							{ TestCollisionMaterial },
							&verse::has_collision::GetCollisionMaterial,
							&verse::has_collision::SetCollisionMaterial);
					});
				It("CollisionMaterial", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_UE_Collision_Material(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 5.0f);
					});
				It("CollisionMaterialPublicAPI", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_UE_Collision_Material_PublicAPI_Interaction(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 5.0f);
					});
			});

		// The Verse tests drive the public accessor the way a creator would; the native one asserts the value
		// reaches the rigid body and the collision settings fragment that navigation relevance is gated on.
		Describe("CanAffectNavigation", [this]()
			{
				It("SettableFromVerseAtRuntime", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_CanAffectNavigation(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 3.0f);
					});

				It("IsIndependentOfCollidableFromVerse", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_CanAffectNavigationIsIndependentOfCollidable(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 3.0f);
					});

				// The point of the flag: a toggle after the mesh is in the scene has to land on the rigid body and
				// be re-authored into the collision settings fragment, otherwise navigation never sees the change.
				It("ToggleReachesRigidBodyAndCollisionSettingsFragment", [this]()
					{
						SERVER_SCOPE();

						verse::test_physics_sphere_mesh_component* SphereMesh = SpawnServerSphere();
						if (!TestNotNull(TEXT("Unable to create sphere mesh on server"), SphereMesh))
						{
							return;
						}

						verse::FVerseRigidBody* RigidBody = SphereMesh->GetVerseRigidBody();
						if (!TestNotNull(TEXT("Sphere mesh has no rigid body"), RigidBody))
						{
							return;
						}

						ENTITY_TEST_TRUE(TEXT("CanAffectNavigation should default to true"), SphereMesh->CanAffectNavigation());
						ENTITY_TEST_TRUE(TEXT("Rigid body should default to affecting navigation"), RigidBody->GetCanAffectNavigation());
						ENTITY_TEST_EQUAL(TEXT("Collision settings fragment should default to affecting navigation"), GetFragmentCanAffectNavigation(SphereMesh), TOptional<bool>{true});

						SphereMesh->SetCanAffectNavigation(Eaccessor{}, false);

						ENTITY_TEST_FALSE(TEXT("CanAffectNavigation should be false"), SphereMesh->CanAffectNavigation());
						ENTITY_TEST_FALSE(TEXT("Rigid body should no longer affect navigation"), RigidBody->GetCanAffectNavigation());
						ENTITY_TEST_EQUAL(TEXT("Collision settings fragment should have been re-authored to false"), GetFragmentCanAffectNavigation(SphereMesh), TOptional<bool>{false});

						SphereMesh->SetCanAffectNavigation(Eaccessor{}, true);

						ENTITY_TEST_TRUE(TEXT("CanAffectNavigation should be true again"), SphereMesh->CanAffectNavigation());
						ENTITY_TEST_TRUE(TEXT("Rigid body should affect navigation again"), RigidBody->GetCanAffectNavigation());
						ENTITY_TEST_EQUAL(TEXT("Collision settings fragment should have been re-authored back to true"), GetFragmentCanAffectNavigation(SphereMesh), TOptional<bool>{true});
					});
			});

		Describe("has_ue_physics_properties", [this]()
			{
				It("Gravity", [this]()
					{
						SERVER_SCOPE();

						FVerseTask Task = ServerTestPhysicsComponent->Test_Gravity(verse::FExecutionContext::GetActiveContext());
						TEST_PHYS_TASK(Task, 0.5f);
					});

				It("GravityGroupIndex", [this]()
					{
						Chaos::FPhysicsSolver* Solver = TestWorld->Server.GetWorld()->GetPhysicsScene()->GetSolver();
						Solver->GetEvolution()->GetGravityForces().SetAcceleration(FVector{ 0.0, 10.0, 0.0 }, 1);

						{
							SERVER_SCOPE();

							FVerseTask Task = ServerTestPhysicsComponent->Test_GravityGroupIndex(verse::FExecutionContext::GetActiveContext());
							TEST_PHYS_TASK(Task, 0.5f);
						}
					});

				It("MaxAngularVelocity", [this]()
					{
						{
							SERVER_SCOPE();

							FVerseTask Task = ServerTestPhysicsComponent->Test_MaxAngularVelocity(verse::FExecutionContext::GetActiveContext());
							TEST_PHYS_TASK(Task, 2.0f);
						}
					});

				It("Test_SleepType", [this]()
					{
						{
							SERVER_SCOPE();

							FVerseTask Task = ServerTestPhysicsComponent->Test_SleepType(verse::FExecutionContext::GetActiveContext());
							TEST_PHYS_TASK(Task, 1.0f);
						}
					});


				It("SetGravityEnabled = false, then true Replicates", [this]() {
					TestPropertyReplication<verse::has_ue_physics_properties>(
						{ false, true },
						&verse::has_ue_physics_properties::GetGravityEnabled,
						&verse::has_ue_physics_properties::SetGravityEnabled); });

				It("SetGravityEnabled = true, then false Replicates", [this]() {
					TestPropertyReplication<verse::has_ue_physics_properties>(
						{ true, false },
						&verse::has_ue_physics_properties::GetGravityEnabled,
						&verse::has_ue_physics_properties::SetGravityEnabled); });

				It("GravityGroupIndex Replicates", [this]() {
					TestPropertyReplication<verse::has_ue_physics_properties>(
						{ 1, 2, 3, 4, 5 },
						&verse::has_ue_physics_properties::GetGravityGroupIndex,
						&verse::has_ue_physics_properties::SetGravityGroupIndex); });

				It("SleepType Replicates", [this]() {
					TestPropertyReplication<verse::has_ue_physics_properties>(
						{ Eue_phys_sleep_type::NeverSleep, Eue_phys_sleep_type::MaterialSleep },
						&verse::has_ue_physics_properties::GetSleepType,
						&verse::has_ue_physics_properties::SetSleepType); });

				It("LinearEtherDrag Replicates", [this]() {
					TestPropertyReplication<verse::has_ue_physics_properties>(
						{ 10.0, 100.0 },
						&verse::has_ue_physics_properties::GetLinearEtherDrag,
						&verse::has_ue_physics_properties::SetLinearEtherDrag); });

				It("StartAwake Replicates", [this]() {
					TestPropertyReplication<verse::has_ue_physics_properties>(
						{ true, false },
						&verse::has_ue_physics_properties::GetStartAwake,
						&verse::has_ue_physics_properties::SetStartAwake); });

				It("MassOverride Replicates", [this]() {
					TestPropertyReplication<verse::has_ue_physics_properties>(
						{ 1.0, 10.0, 100.0 },
						&verse::has_ue_physics_properties::GetMassOverride,
						&verse::has_ue_physics_properties::SetMassOverride); });

				It("MaxAngularVelocity Replicates", [this]() {
					TestPropertyReplication<verse::has_ue_physics_properties, double>(
						{ 10.0, 100.0 },
						&verse::has_ue_physics_properties::GetMaxAngularVelocityDegs,
						&verse::has_ue_physics_properties::SetMaxAngularVelocityDegs,
						[](const double& A, const double& B) -> bool { return FMath::Abs(A - B) < 0.001; }); });

				It("OverridesMaxAngularVelocity Replicates", [this]() {
					TestPropertyReplication<verse::has_ue_physics_properties>(
						{ false, true },
						&verse::has_ue_physics_properties::GetOverridesMaxAngularVelocity,
						&verse::has_ue_physics_properties::SetOverridesMaxAngularVelocity); });

				It("UseCCD Replicates", [this]() {
					TestPropertyReplication<verse::has_ue_physics_properties>(
						{ false, true, false, true },
						&verse::has_ue_physics_properties::GetUseCCD,
						&verse::has_ue_physics_properties::SetUseCCD); });

				// Disabled until Coro pulls from Main and gets 49045701
#if false
				// Not specifically relating to physics yet, but just to test that <predicts> works 
				It("<predicts> signals on client", [this]()
					{
						IConsoleVariable* PredictsConsoleVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.Predicts.Enabled"));
						ENTITY_TEST_NOT_NULL(TEXT("Failed to get Verse.Predicts.Enabled cvar"), PredictsConsoleVariable);
						bool bPredictsEnabled = PredictsConsoleVariable->GetBool();
						if (!bPredictsEnabled)
						{
							FString Warning = TEXT("Verse.Predicts.Enabled cvar is false. This test cannot run unless this cvar was true when the editor started. Use -DPCVars=\"Verse.Predicts.Enabled = 1\". Skipping test.");
							FAutomationTestFramework::Get().GetCurrentTest()->AddWarning(Warning);
							return;
						}

						verse::entity* ServerTestPhysicsPredictsEntity = nullptr;
						verse::entity* ClientTestPhysicsPredictsEntity = nullptr;
						verse::test_physics_predicts_component* ServerTestPhysicsPredictsComp = nullptr;
						verse::test_physics_predicts_component* ClientTestPhysicsPredictsComp = nullptr;

						// Predicts setup
						{
							SERVER_SCOPE();

							TIfNoRuntimeError<TNonNullPtr<verse::test_physics_predicts_component>> SetupTestPredicts = ServerTestPhysicsComponent->SetupTestPredicts(verse::FExecutionContext::GetActiveContext(), ServerSimulationEntity);
							ENTITY_TEST_TRUE(TEXT("SetupTestPredicts failed"), SetupTestPredicts.IsSet());

							ServerTestPhysicsPredictsComp = SetupTestPredicts.GetValue();
							ENTITY_TEST_NOT_NULL(TEXT("SetupTestPredicts failed to create test_physics_predicts_component on the server"), ServerTestPhysicsPredictsComp);

							ServerTestPhysicsPredictsEntity = ServerTestPhysicsPredictsComp->Entity;
							ENTITY_TEST_NOT_NULL(TEXT("SetupTestPredicts failed to create a test entity on the server"), ServerTestPhysicsPredictsEntity);
						}
						PredictsTickAll(5); // Predicts requires a few ticks to get set up
						{
							CLIENT_SCOPE();

							ClientTestPhysicsPredictsEntity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerTestPhysicsPredictsEntity, ClientId));
							ENTITY_TEST_NOT_NULL(TEXT("SetupTestPredicts failed to create a test entity on the client"), ClientTestPhysicsPredictsEntity);

							ClientTestPhysicsPredictsComp = ClientTestPhysicsPredictsEntity->GetComponentByType<verse::test_physics_predicts_component>();
							ENTITY_TEST_NOT_NULL(TEXT("SetupTestPredicts failed to create test_physics_predicts_component on the client"), ClientTestPhysicsPredictsComp);
						}

						PredictsTickAll();

						{
							CLIENT_SCOPE();

							TNotNull<verse::subscribable_event_intrnl*> PredictsEvent = CastChecked<verse::subscribable_event_intrnl>(ClientTestPhysicsPredictsComp->PredictsEvent.Get().GetObject().Get());
							PredictsEvent->Signal(FVerseValue(verse::tuple<>{}));
							ENTITY_TEST_TRUE(TEXT("PredictsEvent didn't signal on the client"), ClientTestPhysicsPredictsComp->Cpp_Marker == 1);
							ENTITY_TEST_TRUE(TEXT("PredictsEvent wasn't predictive. It was only supposed to signal on the client"), ServerTestPhysicsPredictsComp->Cpp_Marker == 0);
						}

						PredictsTickAll();

						{
							SERVER_SCOPE();

							TNotNull<verse::subscribable_event_intrnl*> PredictsEvent = CastChecked<verse::subscribable_event_intrnl>(ServerTestPhysicsPredictsComp->PredictsEvent.Get().GetObject().Get());
							PredictsEvent->Signal(FVerseValue(verse::tuple<>{}));
							ENTITY_TEST_TRUE(TEXT("PredictsEvent didn't signal on the server"), ServerTestPhysicsPredictsComp->Cpp_Marker == 1);
						}
					});
#endif
			});
	}
}

#undef TEST_PHYS_TASK
#undef SERVER_SCOPE
#undef CLIENT_SCOPE

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
