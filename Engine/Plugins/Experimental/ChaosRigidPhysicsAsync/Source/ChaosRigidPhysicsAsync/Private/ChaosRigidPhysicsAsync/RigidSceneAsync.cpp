// Copyright Epic Games, Inc. All Rights Reserved.
#include "ChaosRigidPhysicsAsync/RigidSceneAsync.h"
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
		, Solver(nullptr)
		, SpatialAcceleration(nullptr)
		, StaticBodyPool()
		, DynamicBodyPool()
		, SceneModifiers()
		, ScenePT()
		, bOwnsSolver(false)
	{
		ConstructScene();
	}

	FRigidSceneAsyncGT::FRigidSceneAsyncGT(
		const UE::Physics::FRigidDebugName& InName,
		FPBDRigidsSolver* InSolver)
		: UE::Physics::FRigidScene()
		, Name(InName)
		, SceneSettings()
		, Solver(InSolver)
		, SpatialAcceleration(nullptr)
		, StaticBodyPool()
		, DynamicBodyPool()
		, SceneModifiers()
		, ScenePT()
		, bOwnsSolver(false)
	{
		ConstructScene();
	}

	FRigidSceneAsyncGT::~FRigidSceneAsyncGT()
	{
		check(Solver == nullptr);

		DestructScene();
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

		if (Solver == nullptr)
		{
			// TODO_CHAOSAPI: We should contain an FChaosScene here rather than a raw FPBDRigidsSolver because
			// FChaosScene holds the spatail acceleration. However FPhysicsScene_Chaos inherits FChaosScene so
			// we need to break that inheritance first. Or more likely, extract the context of FChaosScene into
			// a new class which can be used here and there.

			// NOTE: Not using full Async for now - it works but it complicates testing (time shift and interpolation)
			FChaosSolversModule* Module = FChaosSolversModule::GetModule();
			Solver = Module->CreateSolver(/*Owner=*/nullptr, SceneSettings.AsyncDt, SceneSettings.ThreadingMode, FName(*Name.Value()));
			bOwnsSolver = true;
		}

		ScenePT->Startup(GetHandle(), Solver);
	}

	void FRigidSceneAsyncGT::Shutdown()
	{
		ScenePT->Shutdown();

		if (Solver != nullptr)
		{
			if (bOwnsSolver)
			{
				FChaosSolversModule* Module = FChaosSolversModule::GetModule();
				Module->DestroySolver(Solver);
				bOwnsSolver = false;
			}
			else
			{
				// From FPhysicsSolverBase::DestroySolver - we have no easy way to flush commands so this will do for now
				Solver->SetThreadingMode_External(EThreadingModeTemp::SingleThread);
				Solver->AdvanceAndDispatch_External(0);	//flush any pending commands are executed (for example unregister object)
			}

			Solver = nullptr;
		}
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

		if (Solver != nullptr)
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

		if (Solver != nullptr)
		{
			switch (InLockType)
			{
			case ERigidLockType::ReadOnly:
				Solver->GetExternalDataLock_External().ReadUnlock();
				break;
			case ERigidLockType::ReadWrite:
				Solver->GetExternalDataLock_External().WriteUnlock();
				break;
			}
		}
	}

	void FRigidSceneAsyncGT::ActivateBody(FRigidBodyAsyncGT* InBody)
	{
		if (!InBody->IsActive())
		{
			UE_RIGIDPHYSICS_CHECK(InBody->GetProxy() != nullptr);

			// NOTE: Solver handles GT and PT Particles but we need to create a wrapper on the PT.
			Solver->RegisterObject(InBody->GetProxy());

			// NOTE: Currently this does nothing because Solver->RegisterObject will activate the particle
			// via the dirty proxy mechanism.
			Solver->EnqueueCommandImmediate(
				[BodyHandle = InBody->GetHandle(), this]()
				{
					ScenePT->ActivateBody(BodyHandle);
				});
		}
	}

	void FRigidSceneAsyncGT::DeactivateBody(FRigidBodyAsyncGT* InBody)
	{
		if (InBody->IsActive())
		{
			UE_RIGIDPHYSICS_CHECK(InBody->GetProxy() != nullptr);

			Solver->EnqueueCommandImmediate(
				[BodyHandle = InBody->GetHandle(), this]()
				{
					ScenePT->DeactivateBody(BodyHandle);
				});

			// NOTE: Solver handles GT and PT
			Solver->UnregisterObject(InBody->GetProxy());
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
				Solver->EnqueueCommandImmediate(
					[this, BodyHandle = BodyGT->GetHandle(), Proxy = BodyGT->GetProxy()]()
					{
						ScenePT->CreateStaticBodyPT(BodyHandle, Proxy);
					});
			}
		}
		else
		{
			BodyGT = DynamicBodyPool->CreateBody(InName, InMovementType);
			if (BodyGT != nullptr)
			{
				Solver->EnqueueCommandImmediate(
					[this, BodyHandle = BodyGT->GetHandle(), Proxy = BodyGT->GetProxy()]()
					{
						ScenePT->CreateDynamicBodyPT(BodyHandle, Proxy);
					});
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
		UE_RIGIDPHYSICS_CHECK(BodyPool != nullptr);
		UE_RIGIDPHYSICS_CHECK(BodyPool->GetHandle().GetId() == BodyPoolId);

		Solver->EnqueueCommandImmediate(
			[this, BodyHandle = InBody->GetHandle()]()
			{
				ScenePT->DestroyBodyPT(BodyHandle);
			});

		BodyPool->DestroyBody(InBody);
	}

	void FRigidSceneAsyncGT::RegisterModifier(UE::Physics::IRigidSceneModifier* Modifier)
	{
		CheckGameWriteLocked();

		SceneModifiers.Add(Modifier);

		Solver->EnqueueCommandImmediate(
			[Modifier, this]()
			{
				ScenePT->RegisterModifier(Modifier);
			});
	}

	void FRigidSceneAsyncGT::UnregisterModifier(UE::Physics::IRigidSceneModifier* Modifier)
	{
		CheckGameWriteLocked();

		SceneModifiers.Remove(Modifier);

		Solver->EnqueueCommandImmediate(
			[Modifier, this]()
			{
				ScenePT->UnregisterModifier(Modifier);
			});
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

		if (Solver != nullptr)
		{
			OnPreSimulate(Dt);

			Solver->AdvanceAndDispatch_External(Dt);
			Solver->WaitOnPendingTasks_External();
			Solver->UpdateGameThreadStructures();

			OnPostSimulate(Dt);
		}
	}

	void FRigidSceneAsyncGT::OnRigidBodyTransformUpdated(FRigidBodyAsyncGT* Body)
	{
		UpdateRigidBodyInAccelerationStructure(Body);
	}

	void FRigidSceneAsyncGT::UpdateRigidBodyInAccelerationStructure(FRigidBodyAsyncGT* Body)
	{
		using namespace Chaos;
		if (Body == nullptr)
		{
			return;
		}

		if (Body->GetProxy() != nullptr)
		{
			if (FGeometryParticle* Particle = Body->GetProxy()->GetParticle_LowLevel())
			{
				if (SpatialAcceleration != nullptr)
				{
					const FBounds3d Bounds = Body->GetBounds();
					const FAABB3 WorldBounds = FAABB3(Bounds.Min, Bounds.Max);
					const bool bHasBounds = !WorldBounds.IsFull();

					FAccelerationStructureHandle AccelerationHandle(Particle);
					SpatialAcceleration->UpdateElementIn(AccelerationHandle, WorldBounds, bHasBounds, Body->GetProxyAPI().SpatialIdx());
				}

				if (Solver != nullptr)
				{
					Solver->UpdateParticleInAccelerationStructure_External(Particle, EPendingSpatialDataOperation::Update);
				}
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