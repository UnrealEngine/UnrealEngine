// Copyright Epic Games, Inc. All Rights Reserved.
#include "Chaos/Collision/SpatialAccelerationBroadPhase.h"
#include "Chaos/PBDCollisionConstraints.h"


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

		FSortConstraintTask::FSortConstraintTask(Private::FBroadPhaseContext& InBroadPhaseContext)
			: BroadPhaseContext(InBroadPhaseContext)
		{
			CVD_GET_CURRENT_CONTEXT(CVDContext);
		}

		ENamedThreads::Type FSortConstraintTask::GetDesiredThread()
		{
			return ENamedThreads::AnyNormalThreadNormalTask;
		}

		void FSortConstraintTask::Process()
		{
			QUICK_SCOPE_CYCLE_COUNTER(STAT_SortConstraintBatch);
			CVD_SCOPE_CONTEXT(CVDContext);
			BroadPhaseContext.CollisionContext.Allocator->NewActiveConstraints.Sort(
				[](const FPBDCollisionConstraintHandle& L, const FPBDCollisionConstraintHandle& R)
				{
					return L.GetContact().GetCollisionSortKey() < R.GetContact().GetCollisionSortKey();
				});
		}

		FMergeConstraintsTask::FMergeConstraintsTask(Private::FBroadPhaseContext& InBroadPhaseContext, Private::FBroadPhaseContext& InOtherBroadPhaseContext, bool bInNeedSorting)
			: BroadPhaseContext(InBroadPhaseContext)
			, OtherBroadPhaseContext(InOtherBroadPhaseContext)
			, bNeedSorting(bInNeedSorting)
		{
			CVD_GET_CURRENT_CONTEXT(CVDContext);
		}

		ENamedThreads::Type FMergeConstraintsTask::GetDesiredThread()
		{
			return ENamedThreads::AnyNormalThreadNormalTask;
		}
		void FMergeConstraintsTask::Process()
		{
			QUICK_SCOPE_CYCLE_COUNTER(STAT_MergeConstraints);
			CVD_SCOPE_CONTEXT(CVDContext);

			TArray<FPBDCollisionConstraint*>& ThisArray = BroadPhaseContext.CollisionContext.Allocator->NewActiveConstraints;
			TArray<FPBDCollisionConstraint*>& OtherArray = OtherBroadPhaseContext.CollisionContext.Allocator->NewActiveConstraints;

			if (bNeedSorting)
			{
				TArray<FPBDCollisionConstraint*> ResultArray;
				const int32 NumThis = ThisArray.Num();
				const int32 NumOther = OtherArray.Num();
				ResultArray.Reserve(NumThis + NumOther);

				int32 ThisIndex = 0;
				int32 OtherIndex = 0;

				while (ThisIndex < NumThis || OtherIndex < NumOther)
				{
					if (ThisIndex < NumThis && (OtherIndex >= NumOther || ThisArray[ThisIndex]->GetContact().GetCollisionSortKey() < OtherArray[OtherIndex]->GetContact().GetCollisionSortKey()))
					{
						ResultArray.Add(ThisArray[ThisIndex++]);
					}
					else
					{
						check(OtherIndex < NumOther);
						ResultArray.Add(OtherArray[OtherIndex++]);
					}
				}

				ThisArray = MoveTemp(ResultArray);
			}
			else
			{
				ThisArray.Append(OtherArray);
			}
			OtherArray.Reset();
		}
	}
}