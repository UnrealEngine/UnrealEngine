// Copyright Epic Games, Inc. All Rights Reserved.

#include "Chaos/LowLevelTest/ChaosTestHarness.h"
#include "Chaos/LowLevelTest/ChaosTestScene.h"
#include "ChaosRigidPhysicsAsync/RigidFactoryAsync.h"
#include "PBDRigidsSolver.h"
#include "PhysicsInterfaceDeclaresCore.h"
#include "Physics/Experimental/PhysInterface_Chaos.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "RigidPhysics/RigidBody.h"


namespace Chaos::LowLevelTest
{

	// This test is only intended to be run with an attached sampling profiler.
	// It loops for a very long time to faciliate sampling, so don't enable it for regular testing.
	TEST_CASE("ChaosAPIBenchmark", "[.LoopForever][ChaosRBPerBodyLock]")
	{
		using namespace Chaos;
		using namespace Chaos::Rigids::Async;
		using namespace UE::Physics;

		int32 NumBodies = 10000;
		FTransform Transform = FTransform::Identity;

		FRigidFactoryAsync Factory;
		FRigidSceneHandle SceneHandle = Factory.CreateRigidScene(FRigidSceneSettingsAsync());

		// Create the bodies
		TArray<FRigidBodyHandle> BodyHandles;

		if (TRigidScenePtr<FGameContextRW> Scene = SceneHandle.LockRW())
		{
			BodyHandles.Reserve(NumBodies);
			for (int32 BodyIndex = 0; BodyIndex < NumBodies; ++BodyIndex)
			{
				TRigidBodyPtr<FGameContextRW> Body = Scene->CreateRigidBody(MakeRigidName(TEXT("Body{0}"), BodyIndex), ERigidMovementType::Dynamic);
				Scene->RegisterRigidBody(Body);

				BodyHandles.Add(Body);
			}
		}

		// Change transform to prevent early-out
		for (int32 LoopIndex = 0; LoopIndex < 1000000; ++LoopIndex)
		{
			FVector Pos = Transform.GetTranslation() + FVector(100, 0, 0);
			Transform.SetTranslation(Pos);

			for (FRigidBodyHandle BodyHandle : BodyHandles)
			{
				if (TRigidBodyPtr<FGameContextRW> Body = BodyHandle.LockRW())
				{
					Body->InitTransform(Transform);
				}
			}
		}

		if (TRigidScenePtr<FGameContextRW> Scene = SceneHandle.LockRW())
		{
			for (FRigidBodyHandle BodyHandle : BodyHandles)
			{
				Scene->UnregisterRigidBody(BodyHandle);
				Scene->DestroyRigidBody(BodyHandle);
			}
		}
		BodyHandles.Reset();

		Factory.DestroyRigidScene(SceneHandle);
	}

	// This test is only intended to be run with an attached sampling profiler.
	// It loops for a very long time to faciliate sampling, so don't enable it for regular testing.
	TEST_CASE("ChaosAPIBenchmark ProxyComparison", "[.LoopForever][ChaosPerBodyLock]")
	{
		using namespace Chaos;
		using namespace UE::Physics;

		int32 NumBodies = 10000;
		FTransform Transform = FTransform::Identity;

		FChaosTestScene Scene;

		// Create the bodies
		TArray<FSingleParticlePhysicsProxy*> Proxies;
		Proxies.Reserve(NumBodies);
		for (int32 BodyIndex = 0; BodyIndex < NumBodies; ++BodyIndex)
		{
			FSingleParticlePhysicsProxy* Proxy = Scene.AddDynamicBox(TEXT("Box"), Transform, FVector(50, 50, 50));
			Proxies.Add(Proxy);
		}

		for (int32 LoopIndex = 0; LoopIndex < 1000000; ++LoopIndex)
		{
			FVector Pos = Transform.GetTranslation() + FVector(100, 0, 0);
			Transform.SetTranslation(Pos);

			for (FSingleParticlePhysicsProxy* Proxy : Proxies)
			{
				FPhysicsCommand::ExecuteWrite(Proxy, 
					[Proxy, &Transform](const FPhysicsActorHandle& Actor)
					{
						FPhysicsInterface::SetGlobalPose_AssumesLocked(Proxy, Transform);
					});
			}
		}

		Proxies.Reset();
	}



	TEST_CASE("ChaosAPIBenchmark BodyHandle Lock", "[!benchmark][ChaosAPIBenchmark]")
	{
		using namespace Chaos;
		using namespace Chaos::Rigids::Async;
		using namespace UE::Physics;

		int32 NumBodies = 10000;
		FTransform Transform = FTransform::Identity;

		FRigidFactoryAsync Factory;
		FRigidSceneHandle SceneHandle = Factory.CreateRigidScene(FRigidSceneSettingsAsync());

		// Create the bodies
		TArray<FRigidBodyHandle> BodyHandles;

		if (TRigidScenePtr<FGameContextRW> Scene = SceneHandle.LockRW())
		{
			BodyHandles.Reserve(NumBodies);
			for (int32 BodyIndex = 0; BodyIndex < NumBodies; ++BodyIndex)
			{
				TRigidBodyPtr<FGameContextRW> Body = Scene->CreateRigidBody(MakeRigidName(TEXT("Body{0}"), BodyIndex), ERigidMovementType::Dynamic);
				Scene->RegisterRigidBody(Body);

				BodyHandles.Add(Body);
			}
		}

		BENCHMARK("Per-Body Lock")
		{
			// Change transform to prevent early-out
			Transform.SetTranslation(Transform.GetTranslation() + FVector(100, 0, 0));

			for (FRigidBodyHandle BodyHandle : BodyHandles)
			{
				if (TRigidBodyPtr<FGameContextRW> Body = BodyHandle.LockRW())
				{
					Body->InitTransform(Transform);
				}
			}
		};

		BENCHMARK("Scene Lock")
		{
			// Change transform to prevent early-out
			Transform.SetTranslation(Transform.GetTranslation() + FVector(100, 0, 0));

			if (TRigidScenePtr<FGameContextRW> Scene = SceneHandle.LockRW())
			{
				for (FRigidBodyHandle BodyHandle : BodyHandles)
				{
					// Pin does not add a lock - we are already in a scene lock
					if (TRigidBodyPtr<FGameContextRW> Body = BodyHandle.Pin(Scene))
					{
						Body->InitTransform(Transform);
					}
				}
			}
		};

		if (TRigidScenePtr<FGameContextRW> Scene = SceneHandle.LockRW())
		{
			for (FRigidBodyHandle BodyHandle : BodyHandles)
			{
				Scene->UnregisterRigidBody(BodyHandle);
				Scene->DestroyRigidBody(BodyHandle);
			}
		}
		BodyHandles.Reset();

		Factory.DestroyRigidScene(SceneHandle);
	}

	TEST_CASE("ChaosAPIBenchmark BodyHandle Lock ProxyComparison", "[!benchmark][ChaosAPIBenchmark]")
	{
		using namespace Chaos;
		using namespace UE::Physics;

		int32 NumBodies = 10000;
		FTransform Transform = FTransform::Identity;

		FChaosTestScene Scene;

		// Create the bodies
		TArray<FSingleParticlePhysicsProxy*> Proxies;
		Proxies.Reserve(NumBodies);
		for (int32 BodyIndex = 0; BodyIndex < NumBodies; ++BodyIndex)
		{
			FSingleParticlePhysicsProxy* Proxy = Scene.AddDynamicBox(TEXT("Box"), Transform, FVector(50,50,50));
			Proxies.Add(Proxy);
		}

		BENCHMARK("Per-Body Lock")
		{
			// Change transform to prevent early-out
			Transform.SetTranslation(Transform.GetTranslation() + FVector(100, 0, 0));

			for (FSingleParticlePhysicsProxy* Proxy : Proxies)
			{
				FPhysicsCommand::ExecuteWrite(Proxy,
					[Proxy, &Transform](const FPhysicsActorHandle& Actor)
					{
						FPhysicsInterface::SetGlobalPose_AssumesLocked(Proxy, Transform);
					});
			}
		};

		BENCHMARK("Scene Lock")
		{
			// Change transform to prevent early-out
			Transform.SetTranslation(Transform.GetTranslation() + FVector(100, 0, 0));

			FPhysicsCommand::ExecuteWrite(Proxies[0],
				[Proxies, &Transform](const FPhysicsActorHandle& Actor)
				{
					for (FSingleParticlePhysicsProxy* Proxy : Proxies)
					{
						FPhysicsInterface::SetGlobalPose_AssumesLocked(Proxy, Transform);
					}
				});
		};

		Proxies.Reset();
	}

}