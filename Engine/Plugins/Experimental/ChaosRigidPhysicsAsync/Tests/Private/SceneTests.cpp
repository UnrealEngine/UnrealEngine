// Copyright Epic Games, Inc. All Rights Reserved.

#include "Chaos/Collision/ContactPoint.h"
#include "Chaos/LowLevelTest/ChaosTestHarness.h"
#include "Chaos/LowLevelTest/ChaosTestScene.h"
#include "ChaosRigidPhysicsAsync/RigidFactoryAsync.h"
#include "RigidPhysics/RigidBody.h"
#include "RigidPhysics/RigidModifier.h"

namespace Chaos::LowLevelTest
{
	class FTestRigidSceneModifier : public UE::Physics::IRigidSceneModifier
	{
	public:
		virtual void SimPreTick(UE::Physics::TRigidScenePtr<UE::Physics::FSimContextRW>& Context) override final
		{
			if (SimPreTickFunc)
			{
				SimPreTickFunc(Context);
			}
		}

		TFunction<void(UE::Physics::TRigidScenePtr<UE::Physics::FSimContextRW>&)> SimPreTickFunc;
	};


	TEST_CASE("ChaosAsyncExample", "[Chaos][API][Scene][unit]")
	{
		using namespace Chaos;
		using namespace Chaos::Rigids::Async;
		using namespace UE::Physics;

		float Dt = 1.0f / 60.0f;

		SECTION("CreateSceneAndBodyExample")
		{
			// Create an async physics scene
			FRigidFactoryAsync Factory;
			FRigidSceneHandle SceneHandle = Factory.CreateRigidScene(FRigidSceneSettingsAsync());

			// Create a rigid body
			FRigidBodyHandle BodyHandle = SceneHandle.LockRW()->CreateRigidBody(MakeRigidName(TEXT("Body")), ERigidMovementType::Dynamic);

			// Not Allowed from ReadOnly scene handle
			//FRigidBodyHandle BodyHandle2 = SceneHandle.LockRO().CreateRigidBody(MakeRigidName(TEXT("Body")), ERigidMovementType::Dynamic);

			// Set body position from the game thread
			if (TRigidBodyPtr<FGameContextRW> BodyPtr = BodyHandle.LockRW())
			{
				BodyPtr->InitTransform(FTransform(FVector(0.0, 0.0, 100.0)));
			}

			// Tick physics for a while
			for (int TickIndex = 0; TickIndex< 100; ++TickIndex)
			{
				SceneHandle.LockRW()->Tick(Dt);
			}

			// Destroy the body
			SceneHandle.LockRW()->DestroyRigidBody(BodyHandle);

			// Destroy the scene
			Factory.DestroyRigidScene(SceneHandle);
		}

		SECTION("CallbackExample")
		{
			// Create an async physics scene
			FRigidFactoryAsync Factory;
			FRigidSceneHandle SceneHandle = Factory.CreateRigidScene(FRigidSceneSettingsAsync());

			// Create a rigid body
			FRigidBodyHandle BodyHandle = SceneHandle.LockRW()->CreateRigidBody(MakeRigidName(TEXT("Body")), ERigidMovementType::Dynamic);
			SceneHandle.LockRW()->RegisterRigidBody(BodyHandle);

			// An example callback
			FTestRigidSceneModifier SceneModifier;
			SceneModifier.SimPreTickFunc =
				[BodyHandle](TRigidScenePtr<FSimContextRW>& Scene)
				{
					// Pinning the handle with the specified scene restricts the API to only legal functions
					if (TRigidBodyPtr<FSimContextRW> PTBodyPtr = BodyHandle.Pin(Scene))
					{
						// TODO: Still calls the GT functions so it asserts in SingleParticlePhysicsProxy
						PTBodyPtr->InitTransform(FTransform(FVector(0.0, 0.0, 100.0)));
					}
				};

			SceneHandle.LockRW()->RegisterModifier(&SceneModifier);

			// Tick physics for a while
			for (int TickIndex = 0; TickIndex < 100; ++TickIndex)
			{
				SceneHandle.LockRW()->Tick(Dt);
			}

			SceneHandle.LockRW()->UnregisterModifier(&SceneModifier);

			// Destroy the body
			SceneHandle.LockRW()->UnregisterRigidBody(BodyHandle);
			SceneHandle.LockRW()->DestroyRigidBody(BodyHandle);

			// Destroy the scene
			Factory.DestroyRigidScene(SceneHandle);
		}
	}


	TEST_CASE("ChaosAsync", "[Chaos][API][Scene][unit]")
	{
		using namespace Chaos;
		using namespace Chaos::Rigids::Async;
		using namespace UE::Physics;

		float Dt = 1.0f / 60.0f;

		SECTION("CreateScene")
		{
			FRigidFactoryAsync Factory;

			FRigidSceneSettingsAsync SceneSettings;
			FRigidSceneHandle SceneHandle = Factory.CreateRigidScene(SceneSettings);

			SECTION("TickScene")
			{
				SceneHandle.LockRW()->Tick(Dt);
				SceneHandle.LockRW()->Tick(Dt);
			}

			SECTION("CreateAndDestroyBody")
			{
				// Empty RigidBodyHandle
				FRigidBodyHandle BodyHandle;

				// Handle should be invalid (explicit and implicit checks)
				CHECK(!BodyHandle.LockRO().IsValid());
				CHECK(!BodyHandle.LockRO());

				// Create a body
				BodyHandle = SceneHandle.LockRW()->CreateRigidBody(MakeRigidName(TEXT("Body")), ERigidMovementType::Dynamic);

				// Body Handle should be valid
				CHECK(BodyHandle.LockRO().IsValid());
				CHECK(!!BodyHandle.LockRO());

				SceneHandle.LockRW()->Tick(Dt);
				SceneHandle.LockRW()->Tick(Dt);

				// Destroy the body
				SceneHandle.LockRW()->DestroyRigidBody(BodyHandle);

				// RigidBody handle should is invalid (internally the container will 
				// still be valid but the BodyId will not)
				CHECK(!BodyHandle.LockRO().IsValid());
				CHECK(!BodyHandle.LockRO());
			}

			SECTION("BodyHandleDuplication")
			{
				// Create a body
				FRigidBodyHandle BodyHandle = SceneHandle.LockRW()->CreateRigidBody(MakeRigidName(TEXT("Body")), ERigidMovementType::Dynamic);
				CHECK(!!BodyHandle.LockRO());

				// Create a duplicate body handle - it should also be valid
				FRigidBodyHandle BodyHandleDupe = BodyHandle;
				CHECK(!!BodyHandleDupe.LockRO());

				SceneHandle.LockRW()->Tick(Dt);
				SceneHandle.LockRW()->Tick(Dt);

				// Destroy the body
				SceneHandle.LockRW()->DestroyRigidBody(BodyHandle);

				// Body handle should is invalid (references destroyed body)
				CHECK(!BodyHandle.LockRO());
				CHECK(!BodyHandleDupe.LockRO());
			}

			SECTION("SetBodyTransform")
			{
				FRigidBodyHandle BodyHandle = SceneHandle.LockRW()->CreateRigidBody(MakeRigidName(TEXT("Body")), ERigidMovementType::Dynamic);
				FRigidBodyHandle BodyHandleDupe = BodyHandle;

				// Get write access to the body
				if (TRigidBodyPtr<FGameContextRW> BodyPtr = BodyHandle.LockRW())
				{
					REQUIRE(!!BodyPtr);

					// Body starts at the origin
					FVector3d InitialBodyX = BodyPtr->GetTransform().GetTranslation();
					CHECK(InitialBodyX == FVector(0,0,0));

					// Move body
					FVector3d NewBodyX = FVector(100,0,0);
					BodyPtr->InitTransform(FTransform(NewBodyX));

					// Check body has moved and the duplicated handle agrees
					FVector3d FinalBodyX = BodyPtr->GetTransform().GetTranslation();
					CHECK(FinalBodyX == NewBodyX);
					CHECK(BodyHandleDupe.LockRO()->GetTransform().GetTranslation() == FinalBodyX);
				}

				SceneHandle.LockRW()->Tick(Dt);
				SceneHandle.LockRW()->Tick(Dt);

				// Destroy the body
				SceneHandle.LockRW()->DestroyRigidBody(BodyHandle);
			}

			SECTION("InvalidBodyHandleAssertsOnUse")
			{
				// Create a body and immediately destroy it
				FRigidBodyHandle BodyHandle = SceneHandle.LockRW()->CreateRigidBody(MakeRigidName(TEXT("Body")), ERigidMovementType::Dynamic);
				CHECK(!!BodyHandle.LockRO());

				SceneHandle.LockRW()->Tick(Dt);

				SceneHandle.LockRW()->DestroyRigidBody(BodyHandle);
				CHECK(!BodyHandle.LockRO());

				// Get write access to the body - will generate invalid handle
				TRigidBodyPtr<FGameContextRW> BodyPtrRW = BodyHandle.LockRW();
				CHECK(!BodyPtrRW);

				// These calls assert but there's no way to safely verify that happens
				// because we don't use exceptions and check() uses __debugbreak
				//CHECK_THROWS(BodyPtrRW->GetTransform());
				//CHECK_THROWS(BodyPtrRW->SetTransform(FTransform::Identity));
			}

			SECTION("SceneModifierIsCalled")
			{
				std::atomic<int32> SceneModifierCallCount = 0;
				FTestRigidSceneModifier SceneModifier;
				SceneModifier.SimPreTickFunc =
					[&SceneModifierCallCount](TRigidScenePtr<FSimContextRW>& Context)
					{
						++SceneModifierCallCount;
					};

				SceneHandle.LockRW()->RegisterModifier(&SceneModifier);

				SceneHandle.LockRW()->Tick(Dt);
				CHECK(SceneModifierCallCount == 1);

				SceneHandle.LockRW()->Tick(Dt);
				CHECK(SceneModifierCallCount == 2);

				SceneHandle.LockRW()->UnregisterModifier(&SceneModifier);

				SceneHandle.LockRW()->Tick(Dt);
				CHECK(SceneModifierCallCount == 2);
			}

			SECTION("SceneModifierBodyHandles")
			{
				const FVector3d GTBodyX = FVector(100, 0, 0);
				const FVector3d PTBodyX = FVector(200, 0, 0);

				FRigidBodyHandle BodyHandle = SceneHandle.LockRW()->CreateRigidBody(MakeRigidName(TEXT("Body")), ERigidMovementType::Dynamic);
				SceneHandle.LockRW()->RegisterRigidBody(BodyHandle);

				BodyHandle.LockRW()->InitTransform(FTransform(GTBodyX));
				CHECK(BodyHandle.LockRO()->GetTransform().GetTranslation() == GTBodyX);

				// We don't want to particles to move on their own...
				BodyHandle.LockRW()->SetGravityScale(0.0f);

				// A BeginTick SceneModifier that changes the body position to PTBodyX
				FTestRigidSceneModifier SceneModifier;
				SceneModifier.SimPreTickFunc =
					[BodyHandle, GTBodyX, PTBodyX](TRigidScenePtr<FSimContextRW>& Scene)
					{
						TRigidBodyPtr<FSimContextRW> PTBodyPtr = BodyHandle.Pin(Scene);
						CHECK(PTBodyPtr.IsValid());

						if (PTBodyPtr.IsValid())
						{
							// Make sure GT position change is reflected on PT
							CHECK(PTBodyPtr->GetTransform().GetTranslation() == GTBodyX);

							// Change the position of the body
							PTBodyPtr->InitTransform(FTransform(PTBodyX));
							CHECK(PTBodyPtr->GetTransform().GetTranslation() == PTBodyX);
						}
					};

				SceneHandle.LockRW()->RegisterModifier(&SceneModifier);

				// Tick the scene - modifier will be called
				SceneHandle.LockRW()->Tick(Dt);

				// Modifier should have moved the body, and the results
				// should have synched back to the GT
				CHECK(BodyHandle.LockRO()->GetTransform().GetTranslation() == PTBodyX);

				// Put the body back
				BodyHandle.LockRW()->InitTransform(FTransform(GTBodyX));
				CHECK(BodyHandle.LockRO()->GetTransform().GetTranslation() == GTBodyX);

				// Tick the scene - modifier will be called
				SceneHandle.LockRW()->Tick(Dt);

				// Modifier should have moved the body again
				CHECK(BodyHandle.LockRO()->GetTransform().GetTranslation() == PTBodyX);

				// Clean up
				SceneHandle.LockRW()->UnregisterModifier(&SceneModifier);
				SceneHandle.LockRW()->UnregisterRigidBody(BodyHandle);
				SceneHandle.LockRW()->DestroyRigidBody(BodyHandle);
			}

			Factory.DestroyRigidScene(SceneHandle);
		}
	}

} // Chaos::LowLevelTest
