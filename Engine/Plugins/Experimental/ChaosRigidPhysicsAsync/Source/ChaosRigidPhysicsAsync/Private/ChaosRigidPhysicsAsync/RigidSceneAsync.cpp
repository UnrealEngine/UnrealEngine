// Copyright Epic Games, Inc. All Rights Reserved.
#include "ChaosRigidPhysicsAsync/RigidSceneAsync.h"
#include "Chaos/ChaosScene.h"
#include "RigidPhysics/RigidContext.h"
#include "RigidPhysics/RigidModifier.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace Chaos::Rigids::Async
{
	UE_RIGIDPHYSICS_RIGIDTYPED_IMPL(FRigidSceneAsyncGT, UE::Physics::FRigidScene);

	FRigidSceneAsyncGT::FRigidSceneAsyncGT(
		const UE::Physics::FRigidDebugName& InName,
		const FRigidSceneSettingsAsync& InSceneSettings)
		: UE::Physics::FRigidScene()
		, Name(InName)
		, SceneSettings(InSceneSettings)
		, Scene(nullptr)
		, Owner()
		, StaticBodyPool()
		, DynamicBodyPool()
		, SceneModifiers()
		, ScenePT()
		, bOwnsScene(false)
	{
		ConstructScene();
	}

	FRigidSceneAsyncGT::~FRigidSceneAsyncGT()
	{
		DestructScene();
	}

#if WITH_ENGINE
	void FRigidSceneAsyncGT::AddReferencedObjects(FReferenceCollector& Collector)
	{
		Collector.AddReferencedObject(Owner);
		if (Scene != nullptr)
		{
			Scene->AddReferencedObjects(Collector);
		}
	}
#endif

	FPBDRigidsSolver* FRigidSceneAsyncGT::GetSolver() const
	{
		if (Scene != nullptr)
		{
			return Scene->GetSolver();
		}
		return nullptr;
	}

	void FRigidSceneAsyncGT::ConstructScene()
	{
		using namespace UE::Physics;

		FString StaticName = FString::Format(TEXT("{0} Static"), { Name.Value() });

		StaticBodyPool = MakeUnique<FRigidBodyPoolAsyncGT>(this, FRigidDebugName::Make(TEXT("{0} Statics"), Name.Value()));
		RegisterBodyContainer(StaticBodyPool.Get());

		DynamicBodyPool = MakeUnique<FRigidBodyPoolAsyncGT>(this, FRigidDebugName::Make(TEXT("{0} Dynamics"), Name.Value()));
		RegisterBodyContainer(DynamicBodyPool.Get());

		ScenePT = MakeUnique<FRigidSceneAsyncPT>(Name, StaticBodyPool->GetHandle(), DynamicBodyPool->GetHandle());
	}

	void FRigidSceneAsyncGT::DestructScene()
	{
		using namespace UE::Physics;

		ScenePT.Reset();

		UnregisterBodyContainer(DynamicBodyPool.Get());
		DynamicBodyPool.Reset();

		UnregisterBodyContainer(StaticBodyPool.Get());
		StaticBodyPool.Reset();
	}

	void FRigidSceneAsyncGT::Startup()
	{
		using namespace UE::Physics;

		if (Scene == nullptr)
		{
			Scene = new FChaosScene(Owner, SceneSettings.AsyncDt, FName(*Name.Value()));
			bOwnsScene = true;
		}

		ScenePT->Startup(GetHandle(), Scene->GetSolver());
	}

	void FRigidSceneAsyncGT::Shutdown()
	{
		ScenePT->Shutdown();

		if (Scene != nullptr)
		{
			Scene->Flush();

			if (bOwnsScene)
			{
				delete Scene;
			}
		}

		Scene = nullptr;
		bOwnsScene = false;
	}

	void FRigidSceneAsyncGT::RegisterBodyContainer(UE::Physics::IRigidBodyContainer* InContainer)
	{
		using namespace UE::Physics;

		FRigidObjectId ContainerId = GetBodyContainerRegistry()->AddObject(InContainer);
		InContainer->SetId(ContainerId);
	}

	void FRigidSceneAsyncGT::UnregisterBodyContainer(UE::Physics::IRigidBodyContainer* InContainer)
	{
		using namespace UE::Physics;

		GetBodyContainerRegistry()->RemoveObject(InContainer->GetHandle().GetId());
		InContainer->SetId(FRigidObjectId());
	}

	UE::Physics::FRigidSceneHandle FRigidSceneAsyncGT::GetHandle() const
	{
		return UE::Physics::FRigidSceneHandle(const_cast<FRigidSceneAsyncGT*>(this));
	}

	void FRigidSceneAsyncGT::Lock(UE::Physics::ERigidLockType InLockType) const
	{
		using namespace UE::Physics;

		UE_RIGIDPHYSICS_CHECK(IsInGameThreadContext());

		if (FPBDRigidsSolver* Solver = GetSolver())
		{
			switch (InLockType)
			{
			case ERigidLockType::ReadOnly:
				Solver->GetExternalDataLock_External().ReadLock();
				break;
			case ERigidLockType::ReadWrite:
				Solver->GetExternalDataLock_External().WriteLock();
				break;
			}
		}
	}

	void FRigidSceneAsyncGT::Unlock(UE::Physics::ERigidLockType InLockType) const
	{
		using namespace UE::Physics;

		UE_RIGIDPHYSICS_CHECK(IsInGameThreadContext());

		if (FPBDRigidsSolver* Solver = GetSolver())
		{
			switch (InLockType)
			{
			case ERigidLockType::ReadOnly:
				Scene->GetSolver()->GetExternalDataLock_External().ReadUnlock();
				break;
			case ERigidLockType::ReadWrite:
				Scene->GetSolver()->GetExternalDataLock_External().WriteUnlock();
				break;
			}
		}
	}

	void FRigidSceneAsyncGT::ActivateBody(FRigidBodyAsyncGT* InBody)
	{
		if (FPBDRigidsSolver* Solver = GetSolver())
		{
			if (!InBody->IsActive())
			{
				UE_RIGIDPHYSICS_CHECK(InBody->GetProxy() != nullptr);

				// NOTE: ChaosScene handles both GT and PT Particles.
				TArray<FPhysicsActorHandle> ActorHandles;
				ActorHandles.Add(InBody->GetProxy());
				Scene->AddActorsToScene_AssumesLocked(ActorHandles);

				// NOTE: Currently this does nothing because Solver->RegisterObject which is called by
				// AddActorsToScene_AssumesLocked will activate the particle via the dirty proxy mechanism.
				Solver->EnqueueCommandImmediate(
					[BodyHandle = InBody->GetHandle(), this]()
					{
						ScenePT->ActivateBody(BodyHandle);
					});
			}
		}
	}

	void FRigidSceneAsyncGT::DeactivateBody(FRigidBodyAsyncGT* InBody)
	{
		if (FPBDRigidsSolver* Solver = GetSolver())
		{
			if (InBody->IsActive())
			{
				UE_RIGIDPHYSICS_CHECK(InBody->GetProxy() != nullptr);

				Solver->EnqueueCommandImmediate(
					[BodyHandle = InBody->GetHandle(), this]()
					{
						ScenePT->DeactivateBody(BodyHandle);
					});

				// No FChaosScene::RemoveActorsFromScene_AssumesLocked, but it should do this...
				FChaosEngineInterface::RemoveActorFromSolver(InBody->GetProxy(), Solver);
				Scene->RemoveActorFromAccelerationStructure(InBody->GetProxy());
			}
		}
	}

	FRigidBodyAsyncGT* FRigidSceneAsyncGT::CreateBody(const UE::Physics::FRigidDebugName& InName, UE::Physics::ERigidMovementType InMovementType)
	{
		using namespace UE::Physics;
		CheckGameWriteLocked();

		FRigidBodyAsyncGT* BodyGT = nullptr;

		if (InMovementType == ERigidMovementType::Static)
		{
			BodyGT = StaticBodyPool->CreateBody(InName, InMovementType);
			if (BodyGT != nullptr)
			{
				if (FPBDRigidsSolver* Solver = GetSolver())
				{
					Solver->EnqueueCommandImmediate(
						[this, BodyHandle = BodyGT->GetHandle(), Proxy = BodyGT->GetProxy()]()
						{
							ScenePT->CreateStaticBodyPT(BodyHandle, Proxy);
						});
				}
			}
		}
		else
		{
			BodyGT = DynamicBodyPool->CreateBody(InName, InMovementType);
			if (BodyGT != nullptr)
			{
				if (FPBDRigidsSolver* Solver = GetSolver())
				{
					Solver->EnqueueCommandImmediate(
						[this, BodyHandle = BodyGT->GetHandle(), Proxy = BodyGT->GetProxy()]()
						{
							ScenePT->CreateDynamicBodyPT(BodyHandle, Proxy);
						});
				}
			}
		}

		return BodyGT;
	}

	void FRigidSceneAsyncGT::DestroyBody(UE::Physics::IRigidBody* InBody)
	{
		using namespace UE::Physics;
		CheckGameWriteLocked();

		FRigidObjectId BodyPoolId = InBody->GetHandle().GetContainerHandle().GetId();
		IRigidBodyContainer* BodyPool = (BodyPoolId == StaticBodyPool->GetHandle().GetId()) ? StaticBodyPool.Get() : DynamicBodyPool.Get();

		if (BodyPool != nullptr)
		{
			UE_RIGIDPHYSICS_CHECK(BodyPool->GetHandle().GetId() == BodyPoolId);

			if (FPBDRigidsSolver* Solver = GetSolver())
			{
				Solver->EnqueueCommandImmediate(
					[this, BodyHandle = InBody->GetHandle()]()
					{
						ScenePT->DestroyBodyPT(BodyHandle);
					});
			}

			BodyPool->DestroyBody(InBody);
		}
	}

	void FRigidSceneAsyncGT::RegisterModifier(UE::Physics::IRigidSceneModifier* Modifier)
	{
		CheckGameWriteLocked();

		SceneModifiers.Add(Modifier);

		if (FPBDRigidsSolver* Solver = GetSolver())
		{
			Solver->EnqueueCommandImmediate(
				[Modifier, this]()
				{
					ScenePT->RegisterModifier(Modifier);
				});
		}
	}

	void FRigidSceneAsyncGT::UnregisterModifier(UE::Physics::IRigidSceneModifier* Modifier)
	{
		CheckGameWriteLocked();

		SceneModifiers.Remove(Modifier);

		if (FPBDRigidsSolver* Solver = GetSolver())
		{
			Solver->EnqueueCommandImmediate(
			[Modifier, this]()
			{
				ScenePT->UnregisterModifier(Modifier);
			});
		}
	}

	bool FRigidSceneAsyncGT::Query(const UE::Physics::FRigidQueryDesc& QueryDesc, TArray<UE::Physics::FRigidQueryHit>& OutHits)
	{
		CheckGameReadLocked();

		// TODO: Runs the query on the GT
		return false;
	}

	void FRigidSceneAsyncGT::Tick(float Dt)
	{
		CheckGameWriteLocked();

		OnPreSimulate(Dt);

		if (FPBDRigidsSolver* Solver = GetSolver())
		{
			Solver->AdvanceAndDispatch_External(Dt);
			Solver->WaitOnPendingTasks_External();
			Solver->UpdateGameThreadStructures();
		}

		OnPostSimulate(Dt);
	}

	void FRigidSceneAsyncGT::OnRigidBodyTransformUpdated(FRigidBodyAsyncGT* Body)
	{
		UpdateRigidBodyInAccelerationStructure(Body);
	}

	void FRigidSceneAsyncGT::UpdateRigidBodyInAccelerationStructure(FRigidBodyAsyncGT* Body)
	{
		using namespace Chaos;

		if ((Body != nullptr) && (Body->GetProxy() != nullptr) && (Scene != nullptr))
		{
			if (Body->IsActive())
			{
				Scene->UpdateActorInAccelerationStructure(Body->GetProxy());
			}
		}
	}

	void FRigidSceneAsyncGT::CheckGameReadLocked() const
	{
		UE_RIGIDPHYSICS_CHECK(IsInGameThreadContext());

		// TODO_CHAOSAPI: Check read or write lock
		//if (Solver != nullptr)
		//{
		//	Solver->GetExternalDataLock_External().IsReadLocked();
		//}
	}

	void FRigidSceneAsyncGT::CheckGameWriteLocked() const
	{
		UE_RIGIDPHYSICS_CHECK(IsInGameThreadContext());

		// TODO_CHAOSAPI: Check write lock
		//if (Solver != nullptr)
		//{
		//	Solver->GetExternalDataLock_External().IsWriteLocked();
		//}
	}

	void FRigidSceneAsyncGT::OnPreSimulate(FReal Dt)
	{
		using namespace UE::Physics;

		CheckGameWriteLocked();

		FRigidContextGameRW Context = FRigidContextGameRW(this);
		for (IRigidSceneModifier* SceneModifier : SceneModifiers)
		{
			SceneModifier->PreSimulate(Context);
		}
	}

	void FRigidSceneAsyncGT::OnPostSimulate(FReal Dt)
	{
		using namespace UE::Physics;

		CheckGameWriteLocked();

		FRigidContextGameRW Context = FRigidContextGameRW(this);
		for (IRigidSceneModifier* SceneModifier : SceneModifiers)
		{
			SceneModifier->PostSimulate(Context);
		}
	}
}


namespace Chaos::Rigids::Async
{
	UE_RIGIDPHYSICS_RIGIDTYPED_IMPL(FRigidSceneAsyncPT, UE::Physics::IRigidScene);

	FRigidSceneAsyncPT::FRigidSceneAsyncPT(
		const UE::Physics::FRigidDebugName& InName,
		const UE::Physics::FRigidBodyContainerHandle& InStaticBodyPoolHandle,
		const UE::Physics::FRigidBodyContainerHandle& InDynamicBodyPoolHandle)
		: Name(InName)
		, Solver(nullptr)
		, SceneModifiers()
	{
		StaticBodyPool = MakeUnique<FRigidBodyPoolAsyncPT>(InName, InStaticBodyPoolHandle);
		DynamicBodyPool = MakeUnique<FRigidBodyPoolAsyncPT>(InName, InDynamicBodyPoolHandle);
	}

	void FRigidSceneAsyncPT::Lock(UE::Physics::ERigidLockType InLockType) const
	{
	}

	void FRigidSceneAsyncPT::Unlock(UE::Physics::ERigidLockType InLockType) const
	{
	}

	UE::Physics::FRigidSceneHandle FRigidSceneAsyncPT::GetHandle() const
	{
		return SceneHandle;
	}

	void FRigidSceneAsyncPT::RegisterModifier(UE::Physics::IRigidSceneModifier* Modifier)
	{
		CheckSimContext();
		SceneModifiers.Add(Modifier);
	}

	void FRigidSceneAsyncPT::UnregisterModifier(UE::Physics::IRigidSceneModifier* Modifier)
	{
		CheckSimContext();
		SceneModifiers.Remove(Modifier);
	}

	bool FRigidSceneAsyncPT::Query(const UE::Physics::FRigidQueryDesc& QueryDesc, TArray<UE::Physics::FRigidQueryHit>& OutHits)
	{
		CheckSimContext();

		// TODO: Runs the query on the PT

		return false;
	}

	void FRigidSceneAsyncPT::Tick(float Dt)
	{
		checkf(false, TEXT("Not supported from physics thread"));
	}

	UE::Physics::FRigidSceneHandle FRigidSceneAsyncPT::GetSceneHandle() const
	{
		CheckSimContext();
		return SceneHandle;
	}

	void FRigidSceneAsyncPT::Startup(UE::Physics::FRigidSceneHandle InSceneHandle, FPBDRigidsSolver* InSolver)
	{
		CheckGameContext();

		SceneHandle = InSceneHandle;

		Solver = InSolver;

		Solver->GetEvolution()->SetPreIntegrateCallback(
			[this](FReal Dt)
			{
				OnPreTick(Dt);
			});

		Solver->GetEvolution()->SetPostSolveCallback(
			[this](FReal Dt)
			{
				OnPostTick(Dt);
			});
	}

	void FRigidSceneAsyncPT::Shutdown()
	{
		CheckGameContext();

		if (Solver != nullptr)
		{
			Solver->GetEvolution()->SetPreIntegrateCallback([](FReal Dt) {});
			Solver->GetEvolution()->SetPostSolveCallback([](FReal Dt) {});
		}
	}

	void FRigidSceneAsyncPT::ActivateBody(const UE::Physics::FRigidBodyHandle& InBodyHandle)
	{
		CheckSimContext();
	}

	void FRigidSceneAsyncPT::DeactivateBody(const UE::Physics::FRigidBodyHandle& InBodyHandle)
	{
		CheckSimContext();
	}

	void FRigidSceneAsyncPT::CreateStaticBodyPT(const UE::Physics::FRigidBodyHandle& InBodyHandle, FSingleParticlePhysicsProxy* Proxy)
	{
		CheckSimContext();

		StaticBodyPool->CreateBodyPT(InBodyHandle, Proxy);
	}

	void FRigidSceneAsyncPT::CreateDynamicBodyPT(const UE::Physics::FRigidBodyHandle& InBodyHandle, FSingleParticlePhysicsProxy* Proxy)
	{
		CheckSimContext();

		DynamicBodyPool->CreateBodyPT(InBodyHandle, Proxy);
	}

	void FRigidSceneAsyncPT::DestroyBodyPT(const UE::Physics::FRigidBodyHandle& InBodyHandle)
	{
		using UE::Physics::IRigidBodyContainer;

		if (IRigidBodyContainer* BodyContainer = GetBodyContainer(InBodyHandle.GetContainerHandle().GetId()))
		{
			if (FRigidBodyPoolAsyncPT* BodyPool = BodyContainer->AsAChecked<FRigidBodyPoolAsyncPT>())
			{
				BodyPool->DestroyBodyPT(InBodyHandle);
			}
		}
	}

	UE::Physics::IRigidBodyContainer* FRigidSceneAsyncPT::GetBodyContainer(const UE::Physics::FRigidObjectId& InBodyContainerId) const
	{
		CheckSimContext();

		// @TODO_CHAOSAPI: Use a registry here when we need to support more containers
		if (InBodyContainerId == StaticBodyPool->GetHandle().GetId())
		{
			return StaticBodyPool.Get();
		}
		else if (InBodyContainerId == DynamicBodyPool->GetHandle().GetId())
		{
			return DynamicBodyPool.Get();
		}

		return nullptr;
	}

	void FRigidSceneAsyncPT::CheckGameContext() const
	{
		UE_RIGIDPHYSICS_CHECK(IsInGameThreadContext());
	}

	void FRigidSceneAsyncPT::CheckSimContext() const
	{
		UE_RIGIDPHYSICS_CHECK(IsInPhysicsThreadContext());
	}

	void FRigidSceneAsyncPT::OnPreTick(FReal Dt)
	{
		using namespace UE::Physics;

		CheckSimContext();

		FRigidContextSimRW Context = FRigidContextSimRW(this);
		for (IRigidSceneModifier* SceneModifier : SceneModifiers)
		{
			SceneModifier->PreTick(Context);
		}

		// Handle legacy modifiers
		Solver->OnEvolutionPreIntegrate(Dt);
	}

	void FRigidSceneAsyncPT::OnPostTick(FReal Dt)
	{
		using namespace UE::Physics;

		CheckSimContext();

		FRigidContextSimRW Context = FRigidContextSimRW(this);
		for (IRigidSceneModifier* SceneModifier : SceneModifiers)
		{
			SceneModifier->PostTick(Context);
		}

		// Handle legacy modifiers
		Solver->OnEvolutionPostIntegrate(Dt);
	}

}

#endif // UE_RIGIDPHYSICS_API_ENABLED