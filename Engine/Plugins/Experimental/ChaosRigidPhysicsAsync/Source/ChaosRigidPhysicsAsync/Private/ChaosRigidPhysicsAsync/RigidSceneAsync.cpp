// Copyright Epic Games, Inc. All Rights Reserved.
#include "ChaosRigidPhysicsAsync/RigidSceneAsync.h"
#include "RigidPhysics/RigidModifier.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace Chaos::Rigids::Async
{
	FRigidSceneAsyncGT::FRigidSceneAsyncGT(const FRigidSceneSettingsAsync& InSceneSettings)
		: SceneSettings(InSceneSettings)
		, Solver(nullptr)
		, SpatialAcceleration(nullptr)
		, SingleBodyContainer(UE::Physics::FRigidBodyContainerId(0))
		, SceneModifiers()
		, ScenePT()
		, bOwnsSolver(false)
	{
		ScenePT = MakeUnique<FRigidSceneAsyncPT>(UE::Physics::FRigidBodyContainerId(0));
	}

	FRigidSceneAsyncGT::FRigidSceneAsyncGT(FPBDRigidsSolver* InSolver)
		: SceneSettings()
		, Solver(InSolver)
		, SpatialAcceleration(nullptr)
		, SingleBodyContainer(UE::Physics::FRigidBodyContainerId(0))
		, SceneModifiers()
		, ScenePT()
		, bOwnsSolver(false)
	{
		ScenePT = MakeUnique<FRigidSceneAsyncPT>(UE::Physics::FRigidBodyContainerId(0));
	}

	FRigidSceneAsyncGT::~FRigidSceneAsyncGT()
	{
		check(Solver == nullptr);
	}

	UE::Physics::FRigidSceneHandle FRigidSceneAsyncGT::GetSceneHandle() const
	{
		return SceneHandle;
	}

	void FRigidSceneAsyncGT::Startup()
	{
		using namespace UE::Physics;

		SceneHandle = FRigidSceneHandle(AsShared());

		if (Solver == nullptr)
		{
			// NOTE: Not using full Async for now - it works but it complicates testing (time shift and interpolation)
			FChaosSolversModule* Module = FChaosSolversModule::GetModule();
			Solver = Module->CreateSolver(/*Owner=*/nullptr, /*AsyncDt*/-1, EThreadingMode::TaskGraph, SceneSettings.SceneName);
			bOwnsSolver = true;
		}

		SingleBodyContainer.Init(this, Solver);

		ScenePT->Startup(SceneHandle, Solver);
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

	void FRigidSceneAsyncGT::Lock(UE::Physics::EContextLockType InLockType)
	{
		using namespace UE::Physics;

		CHAOSRIGIDPHYSICSASYNC_CHECK(IsInGameThreadContext());

		if (Solver != nullptr)
		{
			switch (InLockType)
			{
			case EContextLockType::ReadOnly:
				Solver->GetExternalDataLock_External().ReadLock();
				break;
			case EContextLockType::ReadWrite:
				Solver->GetExternalDataLock_External().WriteLock();
				break;
			}
		}
	}

	void FRigidSceneAsyncGT::Unlock(UE::Physics::EContextLockType InLockType)
	{
		using namespace UE::Physics;

		CHAOSRIGIDPHYSICSASYNC_CHECK(IsInGameThreadContext());

		if (Solver != nullptr)
		{
			switch (InLockType)
			{
			case EContextLockType::ReadOnly:
				Solver->GetExternalDataLock_External().ReadUnlock();
				break;
			case EContextLockType::ReadWrite:
				Solver->GetExternalDataLock_External().WriteUnlock();
				break;
			}
		}
	}

	FRigidBodyAsyncGT* FRigidSceneAsyncGT::CreateRigidBody(const UE::Physics::FRigidNamePtr& InName, UE::Physics::ERigidMovementType InMovementType)
	{
		CheckGameWriteLocked();

		FRigidBodyAsyncGT* BodyGT = SingleBodyContainer.CreateRigidBody(InName, InMovementType);

		Solver->EnqueueCommandImmediate(
			[this, BodyId = BodyGT->GetBodyIdAsync(), Proxy = BodyGT->Proxy]()
			{
				ScenePT->CreateRigidBody(BodyId, Proxy);
			});

		return BodyGT;
	}

	void FRigidSceneAsyncGT::DestroyRigidBody(const UE::Physics::FRigidBodyHandle& BodyHandle)
	{
		CheckGameWriteLocked();

		if (BodyHandle.GetContainerHandle().GetContainerId() == SingleBodyContainer.GetContainerId())
		{
			UE::Physics::FRigidBodyId BodyId = BodyHandle.GetBodyId();

			SingleBodyContainer.DestroyRigidBody(BodyId);

			Solver->EnqueueCommandImmediate(
				[BodyId, this]()
				{
					ScenePT->DestroyRigidBody(BodyId);
				});
		}
	}

	void FRigidSceneAsyncGT::RegisterRigidBody(const UE::Physics::FRigidBodyHandle& BodyHandle)
	{
		CheckGameWriteLocked();

		if (BodyHandle.GetContainerHandle().GetContainerId() == SingleBodyContainer.GetContainerId())
		{
			SingleBodyContainer.AddRigidBodyToScene(BodyHandle.GetBodyId());

			Solver->EnqueueCommandImmediate(
				[BodyId = BodyHandle.GetBodyId(), this]()
				{
					ScenePT->RegisterRigidBody(BodyId);
				});
		}
	}

	void FRigidSceneAsyncGT::UnregisterRigidBody(const UE::Physics::FRigidBodyHandle& BodyHandle)
	{
		CheckGameWriteLocked();

		if (BodyHandle.GetContainerHandle().GetContainerId() == SingleBodyContainer.GetContainerId())
		{
			SingleBodyContainer.RemoveRigidBodyFromScene(BodyHandle.GetBodyId());

			Solver->EnqueueCommandImmediate(
				[BodyId = BodyHandle.GetBodyId(), this]()
				{
					ScenePT->UnregisterRigidBody(BodyId);
				});
		}
	}

	FRigidBodyContainerAsyncGT* FRigidSceneAsyncGT::GetRigidBodyContainer(const UE::Physics::FRigidBodyContainerId& InBodyContainerId)
	{
		CheckGameReadLocked();

		if (InBodyContainerId == SingleBodyContainer.GetContainerId())
		{
			return &SingleBodyContainer;
		}
		return nullptr;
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

	const char* FRigidSceneAsyncGT::GetTypeName() const
	{ 
		return "FRigidSceneAsyncGT";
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

		if (Body->IsInScene())
		{
			FGeometryParticle* Particle = Body->GetProxy()->GetParticle_LowLevel();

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

	UE::Physics::FRigidSceneHandle FRigidSceneAsyncGT::GetHandle()
	{
		return UE::Physics::FRigidSceneHandle(AsShared());
	}

	void FRigidSceneAsyncGT::CheckGameReadLocked() const
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsInGameThreadContext());

		// TODO_CHAOSAPI: Check read or write lock
		//if (Solver != nullptr)
		//{
		//	Solver->GetExternalDataLock_External().IsReadLocked();
		//}
	}

	void FRigidSceneAsyncGT::CheckGameWriteLocked() const
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsInGameThreadContext());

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

		FGameContextRW Context = FGameContextRW(EContextGamePhase::PreSimulate);
		TRigidScenePtr<FGameContextRW> ScenePtr = UE::Physics::Private::FRigidAccessor::MakeRigidScenePtr(Context, this);

		for (IRigidSceneModifier* SceneModifier : SceneModifiers)
		{
			SceneModifier->PreSimulate(ScenePtr);
		}
	}

	void FRigidSceneAsyncGT::OnPostSimulate(FReal Dt)
	{
		using namespace UE::Physics;

		CheckGameWriteLocked();

		FGameContextRW Context = FGameContextRW(EContextGamePhase::PostSimulate);
		TRigidScenePtr<FGameContextRW> ScenePtr = UE::Physics::Private::FRigidAccessor::MakeRigidScenePtr(Context, this);

		for (IRigidSceneModifier* SceneModifier : SceneModifiers)
		{
			SceneModifier->PostSimulate(ScenePtr);
		}
	}
}


namespace Chaos::Rigids::Async
{
	FRigidSceneAsyncPT::FRigidSceneAsyncPT(const UE::Physics::FRigidBodyContainerId& InSingleBodyContainerId)
		: Solver(nullptr)
		, SingleBodyContainer(InSingleBodyContainerId)
		, SceneModifiers()
		, Context()
	{
	}

	void FRigidSceneAsyncPT::Lock(UE::Physics::EContextLockType InLockType)
	{
		CheckSimContext();
		// Locking not required on the physics thread.
		// All parallel access patterns are controlled by the physics thread itself.
		// No callbacks are called in parallel (yet).
	}

	void FRigidSceneAsyncPT::Unlock(UE::Physics::EContextLockType InLockType)
	{
		CheckSimContext();
		// No lock - see Lock() for comments.
	}

	// TODO_CHAOSAPI: PT and GT APIs are diverging - perhaps IRigidScene needs to be split
	// Or we need to handle particle creation and registeration from the PT...
	FRigidBodyAsyncPT* FRigidSceneAsyncPT::CreateRigidBody(const UE::Physics::FRigidNamePtr& InName, UE::Physics::ERigidMovementType InMovementType)
	{
		CheckSimContext();
		checkf(false, TEXT("Not supported from physics thread"));
		return nullptr;
	}

	void FRigidSceneAsyncPT::DestroyRigidBody(const UE::Physics::FRigidBodyHandle& BodyHandle)
	{
		CheckSimContext();
		checkf(false, TEXT("Not supported from physics thread"));
	}

	void FRigidSceneAsyncPT::RegisterRigidBody(const UE::Physics::FRigidBodyHandle& BodyHandle)
	{
		CheckSimContext();
		checkf(false, TEXT("Not supported from physics thread"));
	}

	void FRigidSceneAsyncPT::UnregisterRigidBody(const UE::Physics::FRigidBodyHandle& BodyHandle)
	{
		CheckSimContext();
		checkf(false, TEXT("Not supported from physics thread"));
	}

	FRigidBodyContainerAsyncPT* FRigidSceneAsyncPT::GetRigidBodyContainer(const UE::Physics::FRigidBodyContainerId& InBodyContainerId)
	{
		CheckSimContext();
		if (InBodyContainerId == SingleBodyContainer.GetContainerId())
		{
			return &SingleBodyContainer;
		}
		return nullptr;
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

	const char* FRigidSceneAsyncPT::GetTypeName() const
	{ 
		return "FRigidSceneAsyncPT";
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

		SingleBodyContainer.Init(this, Solver);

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

	void FRigidSceneAsyncPT::CreateRigidBody(const FRigidBodyIdAsync& InBodyId, FSingleParticlePhysicsProxy* Proxy)
	{
		CheckSimContext();

		SingleBodyContainer.CreateRigidBody(InBodyId, Proxy);
	}

	void FRigidSceneAsyncPT::DestroyRigidBody(const UE::Physics::FRigidBodyId& InBodyId)
	{
		SingleBodyContainer.DestroyRigidBody(InBodyId);
	}

	void FRigidSceneAsyncPT::RegisterRigidBody(const UE::Physics::FRigidBodyId& InBodyId)
	{
		CheckSimContext();
		// Nothing to do because RegisterObject handle GT and PT
		// See FRigidSceneAsyncGT::RegisterRigidBody
	}

	void FRigidSceneAsyncPT::UnregisterRigidBody(const UE::Physics::FRigidBodyId& InBodyId)
	{
		CheckSimContext();
		// Nothing to do because UnegisterObject handle GT and PT
		// See FRigidSceneAsyncGT::UnregisterRigidBody
	}

	void FRigidSceneAsyncPT::CheckGameContext() const
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsInGameThreadContext());
	}

	void FRigidSceneAsyncPT::CheckSimContext() const
	{
		CHAOSRIGIDPHYSICSASYNC_CHECK(IsInPhysicsThreadContext());
	}

	void FRigidSceneAsyncPT::OnPreTick(FReal Dt)
	{
		using namespace UE::Physics;

		CheckSimContext();

		Context.SetSimPhase(EContextSimPhase::PreTick);

		TRigidScenePtr<FSimContextRW> ScenePtr = Private::FRigidAccessor::MakeRigidScenePtr(Context, this);
		for (IRigidSceneModifier* SceneModifier : SceneModifiers)
		{
			SceneModifier->SimPreTick(ScenePtr);
		}

		// Handle legacy modifiers
		Solver->OnEvolutionPreIntegrate(Dt);

		Context.SetSimPhase(EContextSimPhase::None);
	}

	void FRigidSceneAsyncPT::OnPostTick(FReal Dt)
	{
		using namespace UE::Physics;

		CheckSimContext();

		Context.SetSimPhase(EContextSimPhase::PostTick);

		TRigidScenePtr<FSimContextRW> ScenePtr = Private::FRigidAccessor::MakeRigidScenePtr(Context, this);
		for (IRigidSceneModifier* SceneModifier : SceneModifiers)
		{
			SceneModifier->SimPostTick(ScenePtr);
		}

		// Handle legacy modifiers
		Solver->OnEvolutionPostIntegrate(Dt);

		Context.SetSimPhase(EContextSimPhase::None);
	}

}

#endif // UE_RIGIDPHYSICS_API_ENABLED