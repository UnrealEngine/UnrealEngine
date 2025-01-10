// Copyright Epic Games, Inc. All Rights Reserved.
#include "Chaos/Collision/SpatialAccelerationBroadPhase.h"

namespace Chaos
{
	namespace CVars
	{
		int32 NumWorkerCollisionFactor = 2;
		FAutoConsoleVariableRef CVarNumWorkerCollisionFactor(TEXT("p.Chaos.NumWorkerCollisionFactor"), NumWorkerCollisionFactor, TEXT("Set the number of tasks created for collision detection per worker."));
	}
	namespace Private
	{
		FAssignMidPhaseTask::FAssignMidPhaseTask(FSpatialAccelerationBroadPhase& InSpatialAccelerationBroadPhase,Private::FBroadPhaseContext& InBroadPhaseContext)
		: SpatialAccelerationBroadPhase(InSpatialAccelerationBroadPhase)
		, BroadPhaseContext(InBroadPhaseContext)
		{
			CVD_GET_CURRENT_CONTEXT(CVDContext);
		}

		ENamedThreads::Type FAssignMidPhaseTask::GetDesiredThread()
		{
			return ENamedThreads::AnyHiPriThreadHiPriTask;
		}
		void FAssignMidPhaseTask::Process()
		{
			CVD_SCOPE_CONTEXT(CVDContext);
			SpatialAccelerationBroadPhase.AssignMidPhases(BroadPhaseContext);
		}

		FProcessMidPhaseTask::FProcessMidPhaseTask(FSpatialAccelerationBroadPhase& InSpatialAccelerationBroadPhase, Private::FBroadPhaseContext& InBroadPhaseContext, FReal InDt)
		: SpatialAccelerationBroadPhase(InSpatialAccelerationBroadPhase)
		, BroadPhaseContext(InBroadPhaseContext)
		, Dt(InDt)
		{
			CVD_GET_CURRENT_CONTEXT(CVDContext);
		}

		ENamedThreads::Type FProcessMidPhaseTask::GetDesiredThread()
		{
			return ENamedThreads::AnyHiPriThreadHiPriTask;
		}
		void FProcessMidPhaseTask::Process()
		{
			CVD_SCOPE_CONTEXT(CVDContext);
			SpatialAccelerationBroadPhase.ProcessMidPhases(Dt, BroadPhaseContext);
		}
	}
}