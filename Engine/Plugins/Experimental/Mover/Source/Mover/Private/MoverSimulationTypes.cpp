// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoverSimulationTypes.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PBDRigidsSolver.h"
#include "GameFramework/GameStateBase.h"
#include "Physics/NetworkPhysicsComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverSimulationTypes)

namespace DefaultModeNames
{
	const FName Walking = TEXT("Walking");
	const FName Falling = TEXT("Falling");
	const FName Flying  = TEXT("Flying");
	const FName Swimming  = TEXT("Swimming");
}

namespace CommonBlackboard
{
	const FName LastFloorResult = TEXT("LastFloor");
	const FName LastWaterResult = TEXT("LastWater");
	const FName LastFoundDynamicMovementBase = TEXT("LastFoundDynamicMovementBase");
	const FName LastAppliedDynamicMovementBase = TEXT("LastAppliedDynamicMovementBase");
	const FName TimeSinceSupported = TEXT("TimeSinceSupported");

	const FName LastModeChangeRecord = TEXT("LastModeChangeRecord");
}

UScriptStruct* FMoverSimulationEventData::GetScriptStruct() const
{
	checkf(false, TEXT("%hs is being called erroneously. This must be overridden in derived types!"), __FUNCTION__);
	return FMoverSimulationEventData::StaticStruct();
}

FScheduledInstantMovementEffect FScheduledInstantMovementEffect::ScheduleEffect(UWorld* World, const FMoverTimeStep& TimeStep, TSharedPtr<FInstantMovementEffect> InstantMovementEffect, float SchedulingDelaySeconds)
{
	FPhysScene* Scene = World ? World->GetPhysicsScene() : nullptr;
	Chaos::FPhysicsSolver* Solver = Scene ? Scene->GetSolver() : nullptr;
	bool bIsFixedDt = Solver ? Solver->IsUsingFixedDt() : false;
	if (bIsFixedDt)
	{
		int32 ServerFrame = TimeStep.ServerFrame;
		if (SchedulingDelaySeconds != 0.0f)
		{
			const double DeltaTime = Solver->GetAsyncDeltaTime();
			const int32 DelayFrames = (DeltaTime > UE_SMALL_NUMBER) ? FMath::CeilToInt32(SchedulingDelaySeconds / DeltaTime) : 0;
			ServerFrame += DelayFrames;
		}
		return FScheduledInstantMovementEffect(/* ExecutionServerFrame = */ ServerFrame, /* ExecutionServerTime = */ 0.0, /* bIsFixedDt = */ true, InstantMovementEffect);
	}
	else
	{
		AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
		double ServerTime = GameState ? GameState->GetServerWorldTimeSeconds() : 0.0;
		ServerTime += SchedulingDelaySeconds;
		
		return FScheduledInstantMovementEffect(/* ExecutionServerFrame = */ INDEX_NONE, /* ExecutionServerTime = */ ServerTime, /* bIsFixedDt = */ false, InstantMovementEffect);
	}
}

FScheduledInstantMovementEffect FScheduledInstantMovementEffect::ScheduleEffectForNextFrame(UWorld* World, const FMoverTimeStep& TimeStep, TSharedPtr<FInstantMovementEffect> InstantMovementEffect)
{
	FPhysScene* Scene = World ? World->GetPhysicsScene() : nullptr;
	Chaos::FPhysicsSolver* Solver = Scene ? Scene->GetSolver() : nullptr;
	bool bIsFixedDt = Solver ? Solver->IsUsingFixedDt() : false;
	if (bIsFixedDt)
	{
		int32 ServerFrame = TimeStep.ServerFrame + 1;

		return FScheduledInstantMovementEffect(/* ExecutionServerFrame = */ ServerFrame, /* ExecutionServerTime = */ 0.0, /* bIsFixedDt = */ true, InstantMovementEffect);
	}
	else
	{
		AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
		double ServerTime = GameState ? GameState->GetServerWorldTimeSeconds() : 0.0;
		ServerTime += UE_KINDA_SMALL_NUMBER;

		return FScheduledInstantMovementEffect(/* ExecutionServerFrame = */ INDEX_NONE, /* ExecutionServerTime = */ ServerTime, /* bIsFixedDt = */ false, InstantMovementEffect);
	}
}

namespace UE::Mover
{
	void FSimulationOutputData::Reset()
	{
		SyncState.Reset();
		LastUsedInputCmd.Reset();
		AdditionalOutputData.Empty();
		Events.Empty();
		bIsValid = false;
	}

	void FSimulationOutputData::Interpolate(const FSimulationOutputData& From, const FSimulationOutputData& To, float Alpha, double SimTimeMs)
	{
		SyncState.Interpolate(&From.SyncState, &To.SyncState, Alpha);
		LastUsedInputCmd.Interpolate(&From.LastUsedInputCmd, &To.LastUsedInputCmd, Alpha);
		AdditionalOutputData.Interpolate(From.AdditionalOutputData, To.AdditionalOutputData, Alpha);
	}

	void FSimulationOutputRecord::FData::Reset()
	{
		TimeStep = FMoverTimeStep();
		SimOutputData.Reset();
	}

	void FSimulationOutputRecord::Add(const FMoverTimeStep& InTimeStep, const FSimulationOutputData& InData)
	{
		CurrentIndex = (CurrentIndex + 1) % 2;
		Data[CurrentIndex] = { InTimeStep, InData };

		// Transfer events to local Events array
		for (TSharedPtr<FMoverSimulationEventData>& Event : Data[CurrentIndex].SimOutputData.Events)
		{
			Events.Add(Event);
		}
		Data[CurrentIndex].SimOutputData.Events.Empty();
	}

	const FSimulationOutputData& FSimulationOutputRecord::GetLatest() const
	{
		return Data[CurrentIndex].SimOutputData;
	}

	void FSimulationOutputRecord::CreateInterpolatedResult(double AtBaseTimeMs, FMoverTimeStep& OutTimeStep, FSimulationOutputData& OutData)
	{
		const uint8 PrevIndex = (CurrentIndex + 1) % 2;
		const double PrevTimeMs = Data[PrevIndex].TimeStep.BaseSimTimeMs;
		const double CurrTimeMs = Data[CurrentIndex].TimeStep.BaseSimTimeMs;

		if (FMath::IsNearlyEqual(PrevTimeMs, CurrTimeMs) || (AtBaseTimeMs >= CurrTimeMs))
		{
			OutData = Data[CurrentIndex].SimOutputData;
			OutTimeStep = Data[CurrentIndex].TimeStep;
		}
		else if (AtBaseTimeMs <= PrevTimeMs)
		{
			OutData = Data[PrevIndex].SimOutputData;
			OutTimeStep = Data[PrevIndex].TimeStep;
		}
		else
		{
			const float Alpha = FMath::Clamp((AtBaseTimeMs - PrevTimeMs) / (CurrTimeMs - PrevTimeMs), 0.0f, 1.0f);
			OutData.Interpolate(Data[PrevIndex].SimOutputData, Data[CurrentIndex].SimOutputData, Alpha, AtBaseTimeMs);
			OutTimeStep = Data[PrevIndex].TimeStep;
		}

		OutTimeStep.BaseSimTimeMs = AtBaseTimeMs;

		for (TSharedPtr<FMoverSimulationEventData>& Event : Events)
		{
			if (Event->Context.EventTimeMs <= AtBaseTimeMs)
			{
				OutData.Events.Add(MoveTemp(Event));
			}
		}

		Events.RemoveAll([](const TSharedPtr<FMoverSimulationEventData> Event) {
			return !Event.IsValid();
			});
	}

	void FSimulationOutputRecord::Clear()
	{
		CurrentIndex = 1;
		Data[0].Reset();
		Data[1].Reset();
		Events.Empty();
	}

} // namespace UE::Mover
