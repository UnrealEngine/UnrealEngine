// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosMover/Character/ChaosCharacterMoverComponent.h"

#include "ChaosMover/Backends/ChaosMoverBackend.h"
#include "ChaosMover/Character/ChaosCharacterInputs.h"
#include "ChaosMover/Character/Modes/ChaosFallingMode.h"
#include "ChaosMover/Character/Modes/ChaosFlyingMode.h"
#include "ChaosMover/Character/Modes/ChaosWalkingMode.h"
#include "ChaosMover/ChaosMoverLog.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "DefaultMovementSet/CharacterMoverSimulationTypes.h"
#include "GameFramework/Pawn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosCharacterMoverComponent)

UChaosCharacterMoverComponent::UChaosCharacterMoverComponent()
{
	// Default movement modes
	MovementModes.Add(DefaultModeNames::Walking, CreateDefaultSubobject<UChaosWalkingMode>(TEXT("DefaultChaosWalkingMode")));
	MovementModes.Add(DefaultModeNames::Falling, CreateDefaultSubobject<UChaosFallingMode>(TEXT("DefaultChaosFallingMode")));
	MovementModes.Add(DefaultModeNames::Flying, CreateDefaultSubobject<UChaosFlyingMode>(TEXT("DefaultChaosFlyingMode")));

	StartingMovementMode = DefaultModeNames::Falling;

	bHandleJump = false;
	bHandleStanceChanges = false;

	BackendClass = UChaosMoverBackendComponent::StaticClass();
}

void UChaosCharacterMoverComponent::OnMoverPreSimulationTick(const FMoverTimeStep& TimeStep, const FMoverInputCmdContext& InputCmd)
{
	// This overrides the base class to make sure that it doesn't do anything. We do this
	// because the stance modifier and jump handling of the base is not async physics friendly
}

void UChaosCharacterMoverComponent::ProcessSimulationEvent(const FMoverSimulationEventData& EventData)
{
	Super::ProcessSimulationEvent(EventData);

	if (const FLandedEventData* LandedData = EventData.CastTo<FLandedEventData>())
	{
		NotifyOnLanded(*LandedData);
	}
	if (const FJumpedEventData* JumpedData = EventData.CastTo<FJumpedEventData>())
	{
		OnJumped.Broadcast(JumpedData->JumpStartHeight);
	}
	if (const FStanceModifiedEventData* StanceModifiedEvent = EventData.CastTo<FStanceModifiedEventData>())
	{
		OnStanceModified(*StanceModifiedEvent);
	}
}

void UChaosCharacterMoverComponent::DoQueueNextMode(FName DesiredModeName, bool bShouldReenter)
{
	Super::DoQueueNextMode(DesiredModeName, bShouldReenter);

	if (QueuedModeTransitionName != NAME_None)
	{ 
		const FName NextModeName = QueuedModeTransitionName;
		if (NextModeName != NAME_None)
		{
			UE_LOG(LogChaosMover, Log, TEXT("%s (%s) Overwriting of queued mode change (%s) with (%s)"), *GetNameSafe(GetOwner()), *UEnum::GetValueAsString(GetOwner()->GetLocalRole()), *NextModeName.ToString(), *DesiredModeName.ToString());
		}
	}

	QueuedModeTransitionName = DesiredModeName;
}

FName UChaosCharacterMoverComponent::GetNextMovementModeName() const
{
	if (QueuedModeTransitionName != NAME_None)
	{
		return QueuedModeTransitionName;
	}

	return GetMovementModeName();
}

void UChaosCharacterMoverComponent::ClearQueuedMode()
{
	QueuedModeTransitionName = NAME_None;
}

void UChaosCharacterMoverComponent::SetAdditionalSimulationOutput(const FMoverDataCollection& Data)
{
	Super::SetAdditionalSimulationOutput(Data);

	if (const FFloorResultData* FloorData = Data.FindDataByType<FFloorResultData>())
	{
		bFloorResultSet = true;
		LatestFloorResult = FloorData->FloorResult;
	}

	if (const FChaosWaterResultData* WaterData = Data.FindDataByType<FChaosWaterResultData>())
	{
		bWaterResultSet = true;
		LatestWaterResult = WaterData->WaterResult;
	}
}

bool UChaosCharacterMoverComponent::TryGetLastWaterResult(FWaterCheckResult& OutWaterResult) const
{
	if (bWaterResultSet)
	{
		OutWaterResult = LatestWaterResult;
		return true;
	}
	return false;
}

bool UChaosCharacterMoverComponent::TryGetFloorCheckHitResult(FHitResult& OutHitResult) const
{
	if (bFloorResultSet)
	{
		OutHitResult = LatestFloorResult.HitResult;
		return true;
	}
	else
	{
		return Super::TryGetFloorCheckHitResult(OutHitResult);
	}
}

void UChaosCharacterMoverComponent::ProduceInput(const int32 DeltaTimeMS, FMoverInputCmdContext* Cmd)
{
	ProduceInputImpl(DeltaTimeMS, Cmd);
}

void UChaosCharacterMoverComponent::ProduceServerInput(const int32 DeltaTimeMS, FMoverInputCmdContext* Cmd)
{
	ProduceInputImpl(DeltaTimeMS, Cmd);
}

void UChaosCharacterMoverComponent::ProduceInputImpl(const int32 DeltaTimeMS, FMoverInputCmdContext* Cmd)
{
	if (!ensure(Cmd))
	{
		return;
	}

	Super::ProduceInput(DeltaTimeMS, Cmd);

	// Add launch input data if launch velocity is set
	if (!LaunchVelocityOrImpulse.IsZero())
	{
		FChaosMoverLaunchInputs& LaunchInputs = Cmd->InputCollection.FindOrAddMutableDataByType<FChaosMoverLaunchInputs>();
		LaunchInputs.LaunchVelocityOrImpulse = LaunchVelocityOrImpulse;
		LaunchInputs.Mode = LaunchMode;

		LaunchVelocityOrImpulse = FVector::ZeroVector;
	}

	if (QueuedModeTransitionName != NAME_None)
	{
		FCharacterDefaultInputs& CharacterDefaultInputs = Cmd->InputCollection.FindOrAddMutableDataByType<FCharacterDefaultInputs>();
		CharacterDefaultInputs.SuggestedMovementMode = QueuedModeTransitionName;

		ClearQueuedMode();
	}

	if (bCrouchInputPending)
	{
		if ((bWantsToCrouch && CanCrouch()) || !bWantsToCrouch)
		{
			FChaosMoverCrouchInputs& CrouchInputs = Cmd->InputCollection.FindOrAddMutableDataByType<FChaosMoverCrouchInputs>();
			CrouchInputs.bWantsToCrouch = bWantsToCrouch;
		}

		bCrouchInputPending = false;
	}

	if (bCancelMovementOverrides)
	{
		FChaosMovementSettingsOverridesRemover& MovementSettingsRemover = Cmd->InputCollection.FindOrAddMutableDataByType<FChaosMovementSettingsOverridesRemover>();
		MovementSettingsRemover.ModeName = ModeToOverrideSettings;

		bCancelMovementOverrides = false;
	}

	if (bOverrideMovementSettings)
	{
		FChaosMovementSettingsOverrides& MovementSettings = Cmd->InputCollection.FindOrAddMutableDataByType<FChaosMovementSettingsOverrides>();
		MovementSettings.MaxSpeedOverride = MaxSpeedOverride;
		MovementSettings.AccelerationOverride = AccelerationOverride;
		MovementSettings.ModeName = ModeToOverrideSettings;

		bOverrideMovementSettings = false;
	}
}

void UChaosCharacterMoverComponent::Launch(const FVector& VelocityOrImpulse, EChaosMoverVelocityEffectMode Mode)
{
	LaunchVelocityOrImpulse = VelocityOrImpulse;
	LaunchMode = Mode;
}

void UChaosCharacterMoverComponent::Crouch()
{
	Super::Crouch();
	bCrouchInputPending = true;
}

void UChaosCharacterMoverComponent::UnCrouch()
{
	Super::UnCrouch();
	bCrouchInputPending = true;
}

void UChaosCharacterMoverComponent::OnStanceModified(const FStanceModifiedEventData& EventData)
{
	// Update bWantsToCrouch without triggering networked crouch input
	if (EventData.NewStance == EStanceMode::Invalid)
	{
		bWantsToCrouch = false;
	}
	else if (EventData.NewStance == EStanceMode::Crouch)
	{
		bWantsToCrouch = true;
	}
	
	OnStanceChanged.Broadcast(EventData.OldStance, EventData.NewStance);
}

void UChaosCharacterMoverComponent::NotifyOnLanded(const FLandedEventData& LandedEvent)
{
	OnLanded(LandedEvent);
	OnLandedDelegate.Broadcast(this, LandedEvent);
}

void UChaosCharacterMoverComponent::OnLanded(const FLandedEventData& LandedEvent)
{
	
}

void UChaosCharacterMoverComponent::OverrideMovementSettings(const FChaosMovementSettingsOverrides Overrides)
{
	ModeToOverrideSettings = Overrides.ModeName;
	MaxSpeedOverride = FMath::Max(Overrides.MaxSpeedOverride, 0.0f);
	AccelerationOverride = FMath::Max(Overrides.AccelerationOverride, 0.0f);
	bOverrideMovementSettings = true;
}

void UChaosCharacterMoverComponent::CancelMovementSettingsOverrides(FName ModeName)
{
	ModeToOverrideSettings = ModeName;
	bCancelMovementOverrides = true;
}
