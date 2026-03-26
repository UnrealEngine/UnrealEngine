// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosMover/Character/Modes/ChaosCharacterCompositeMovementMode.h"
#include "Chaos/Character/CharacterGroundConstraintSettings.h"
#include "ChaosMover/ChaosMoverLog.h"
#include "Misc/DataValidation.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosCharacterCompositeMovementMode)


UChaosCharacterCompositeMovementMode::UChaosCharacterCompositeMovementMode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SharedSettingsClasses.Add(USharedChaosCharacterMovementSettings::StaticClass());
}

void UChaosCharacterCompositeMovementMode::OnRegistered(const FName ModeName, const FMoverSimContext& SimContext)
{
	Super::OnRegistered(ModeName, SimContext);

	CachedCharacterInterface = Cast<IChaosCharacterMovementModeInterface>(MoveExecutor);
	CachedConstraintInterface = Cast<IChaosCharacterConstraintMovementModeInterface>(MoveExecutor);

	ensureMsgf(CachedCharacterInterface,
		TEXT("%s: MoveExecutor (%s) must implement IChaosCharacterMovementModeInterface to be used with UChaosCharacterCompositeMovementMode."),
		*GetName(), *GetNameSafe(MoveExecutor));

	ensureMsgf(CachedConstraintInterface,
		TEXT("%s: MoveExecutor (%s) must implement IChaosCharacterConstraintMovementModeInterface to be used with UChaosCharacterCompositeMovementMode."),
		*GetName(), *GetNameSafe(MoveExecutor));
}

void UChaosCharacterCompositeMovementMode::OnUnregistered(const FMoverSimContext& SimContext)
{
	CachedCharacterInterface = nullptr;
	CachedConstraintInterface = nullptr;

	Super::OnUnregistered(SimContext);
}

#if WITH_EDITOR
EDataValidationResult UChaosCharacterCompositeMovementMode::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);

	if (MoveExecutor)
	{
		if (!Cast<IChaosCharacterMovementModeInterface>(MoveExecutor))
		{
			Context.AddError(FText::FromString(FString::Printf(
				TEXT("MoveExecutor '%s' must implement IChaosCharacterMovementModeInterface."),
				*GetNameSafe(MoveExecutor))));
			Result = EDataValidationResult::Invalid;
		}

		if (!Cast<IChaosCharacterConstraintMovementModeInterface>(MoveExecutor))
		{
			Context.AddError(FText::FromString(FString::Printf(
				TEXT("MoveExecutor '%s' must implement IChaosCharacterConstraintMovementModeInterface."),
				*GetNameSafe(MoveExecutor))));
			Result = EDataValidationResult::Invalid;
		}
	}

	return Result;
}
#endif

// ---------------------------------------------------------------------------
// IChaosCharacterMovementModeInterface — delegated to MoveExecutor
// ---------------------------------------------------------------------------

float UChaosCharacterCompositeMovementMode::GetTargetHeight() const
{
	return CachedCharacterInterface ? CachedCharacterInterface->GetTargetHeight() : 0.f;
}

float UChaosCharacterCompositeMovementMode::GetGroundQueryRadius() const
{
	return CachedCharacterInterface ? CachedCharacterInterface->GetGroundQueryRadius() : 0.f;
}

float UChaosCharacterCompositeMovementMode::GetMaxWalkSlopeCosine() const
{
	return CachedCharacterInterface ? CachedCharacterInterface->GetMaxWalkSlopeCosine() : 0.f;
}

bool UChaosCharacterCompositeMovementMode::ShouldCharacterRemainUpright() const
{
	return CachedCharacterInterface ? CachedCharacterInterface->ShouldCharacterRemainUpright() : true;
}

float UChaosCharacterCompositeMovementMode::GetMaxSpeed() const
{
	return CachedCharacterInterface ? CachedCharacterInterface->GetMaxSpeed() : 0.f;
}

void UChaosCharacterCompositeMovementMode::OverrideMaxSpeed(float Value)
{
	if (CachedCharacterInterface)
	{
		CachedCharacterInterface->OverrideMaxSpeed(Value);
	}
}

void UChaosCharacterCompositeMovementMode::ClearMaxSpeedOverride()
{
	if (CachedCharacterInterface)
	{
		CachedCharacterInterface->ClearMaxSpeedOverride();
	}
}

float UChaosCharacterCompositeMovementMode::GetAcceleration() const
{
	return CachedCharacterInterface ? CachedCharacterInterface->GetAcceleration() : 0.f;
}

void UChaosCharacterCompositeMovementMode::OverrideAcceleration(float Value)
{
	if (CachedCharacterInterface)
	{
		CachedCharacterInterface->OverrideAcceleration(Value);
	}
}

void UChaosCharacterCompositeMovementMode::ClearAccelerationOverride()
{
	if (CachedCharacterInterface)
	{
		CachedCharacterInterface->ClearAccelerationOverride();
	}
}

void UChaosCharacterCompositeMovementMode::UpdateCurrentFloor(const FMoverTimeStep& TimeStep) const
{
	if (CachedCharacterInterface)
	{
		CachedCharacterInterface->UpdateCurrentFloor(TimeStep);
	}
}

// ---------------------------------------------------------------------------
// IChaosCharacterConstraintMovementModeInterface — delegated to MoveExecutor
// ---------------------------------------------------------------------------

bool UChaosCharacterCompositeMovementMode::ShouldEnableConstraint() const
{
	return CachedConstraintInterface ? CachedConstraintInterface->ShouldEnableConstraint() : false;
}

void UChaosCharacterCompositeMovementMode::UpdateConstraintSettings(Chaos::FCharacterGroundConstraintSettings& ConstraintSettings) const
{
	if (CachedConstraintInterface)
	{
		CachedConstraintInterface->UpdateConstraintSettings(ConstraintSettings);
	}
}
