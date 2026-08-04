// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosDeformableBase/DeformableSimulationProxyBase.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "ProfilingDebugging/CsvProfiler.h"

namespace UE::Chaos::Deformable
{
	FDeformableSimulationProxyBase::FDeformableSimulationProxyBase()
		: NumKinematicParticles(0)
		, NumDynamicParticles(0)
		, NumIterations(0)
		, NumSubsteps(0)
		, SimulationTime(0.f)
		, bIsTeleported(false)
		, MaxDeltaTime(UPhysicsSettings::Get()->MaxPhysicsDeltaTime)
	{
	}

	FDeformableSimulationProxyBase::~FDeformableSimulationProxyBase() = default;

	const TMap<int32, FClothSimulData>& FDeformableSimulationProxyBase::GetCurrentSimulationData_AnyThread() const
	{
		// This is called during EndOfFrameUpdates, usually in a parallel-for loop, so the simulation task
		// cannot be waited for here. Hosts must complete the parallel simulation on the game thread first
		// (CompleteParallelSimulation_GameThread); until then this returns an empty map.
		if (!IsValidRef(ParallelTask) || ParallelTask->IsComplete())
		{
			return CurrentSimulationData;
		}
		static const TMap<int32, FClothSimulData> EmptyClothSimulationData;
		return EmptyClothSimulationData;
	}

	void FDeformableSimulationProxyBase::WaitForParallelSimulationTask_GameThread()
	{
		check(IsInGameThread());
		if (IsValidRef(ParallelTask))
		{
			// Deformable proxies charge their waits to the cloth bucket too, keeping the established EventWait/Cloth series intact
			CSV_SCOPED_SET_WAIT_STAT(Cloth);

			// There's a simulation in flight
			FTaskGraphInterface::Get().WaitUntilTaskCompletes(ParallelTask, ENamedThreads::GameThread);

			// No longer need this task, it has completed
			ParallelTask.SafeRelease();
		}
	}

	void FDeformableSimulationProxyBase::WaitForParallelInitialization_GameThread()
	{
		check(IsInGameThread());
		if (IsValidRef(ParallelInitializationTask))
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(DeformableSimulationProxyBase_WaitForParallelInitialization);
			// Deformable proxies charge their waits to the cloth bucket too, keeping the established EventWait/Cloth series intact
			CSV_SCOPED_SET_WAIT_STAT(Cloth);

			FTaskGraphInterface::Get().WaitUntilTaskCompletes(ParallelInitializationTask, ENamedThreads::GameThread);

			// No longer need this task, it has completed
			ParallelInitializationTask.SafeRelease();
		}
	}
}
