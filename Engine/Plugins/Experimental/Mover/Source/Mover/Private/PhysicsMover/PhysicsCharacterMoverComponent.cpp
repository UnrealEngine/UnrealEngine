// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsMover/PhysicsCharacterMoverComponent.h"

#include "PhysicsMover/Modes/PhysicsDrivenFallingMode.h"
#include "PhysicsMover/Modes/PhysicsDrivenFlyingMode.h"
#include "PhysicsMover/Modes/PhysicsDrivenWalkingMode.h"
#include "PhysicsMover/MovementModifiers/PhysicsStanceModifier.h"
#include "Backends/MoverNetworkPhysicsLiaison.h"

UPhysicsCharacterMoverComponent::UPhysicsCharacterMoverComponent()
{
	// Override with physics movement modes
	MovementModes.Add(DefaultModeNames::Walking, CreateDefaultSubobject<UPhysicsDrivenWalkingMode>(TEXT("PhysicsDrivenWalkingMode")));
	MovementModes.Add(DefaultModeNames::Falling, CreateDefaultSubobject<UPhysicsDrivenFallingMode>(TEXT("PhysicsDrivenFallingMode")));
	MovementModes.Add(DefaultModeNames::Flying,  CreateDefaultSubobject<UPhysicsDrivenFlyingMode>(TEXT("PhysicsDrivenFlyingMode")));

	BackendClass = UMoverNetworkPhysicsLiaisonComponent::StaticClass();

	bHandleJump = false;
}

void UPhysicsCharacterMoverComponent::BeginPlay()
{
	Super::BeginPlay();

	OnPreMovement.AddDynamic(this, &UPhysicsCharacterMoverComponent::OnMoverPreMovement);
	OnPostSimulationTick.AddDynamic(this, &UPhysicsCharacterMoverComponent::OnMoverPostSimulationTick);

	if (bHandleJump)
	{
		UE_LOG(LogMover, Warning, TEXT("Handle Jump flag is ignored for Physics Character Mover Component; jumps are handled via the Physics Jump Check Transition."));
	}
}

void UPhysicsCharacterMoverComponent::OnMoverPreMovement(const FMoverTimeStep& TimeStep, const FMoverInputCmdContext& InputCmd, const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState)
{
	const FPhysicsStanceModifier* StanceModifier = static_cast<const FPhysicsStanceModifier*>(FindMovementModifier(StanceModifierHandle));
	// This is a fail safe in case our handle was bad - try finding the modifier by type if we can
	if (!StanceModifier)
	{
		StanceModifier = FindMovementModifierByType<FPhysicsStanceModifier>();
	}

	EStanceMode OldActiveStance = EStanceMode::Invalid;
	if (StanceModifier)
	{
		OldActiveStance = StanceModifier->ActiveStance;
	}

	const bool bIsCrouching = HasGameplayTag(Mover_IsCrouching, true);
	if (bIsCrouching && (!bWantsToCrouch || !CanCrouch()))
	{
		if (StanceModifier && StanceModifier->CanExpand_Internal(this, UpdatedComponent, SyncState))
		{
			CancelModifierFromHandle(StanceModifier->GetHandle());
			StanceModifierHandle.Invalidate();

			StanceModifier = nullptr;
		}
	}
	else if (!bIsCrouching && bWantsToCrouch && CanCrouch())
	{
		TSharedPtr<FPhysicsStanceModifier> NewStanceModifier = MakeShared<FPhysicsStanceModifier>();
		StanceModifierHandle = QueueMovementModifier(NewStanceModifier);

		StanceModifier = NewStanceModifier.Get();
	}

	// Ensure that StanceModifierHandle is consistent with the crouch state 
	if(!bIsCrouching && !bWantsToCrouch && StanceModifierHandle.IsValid())
	{
		StanceModifierHandle.Invalidate();
	}
}

void UPhysicsCharacterMoverComponent::OnMoverPostSimulationTick(const FMoverTimeStep& TimeStep)
{
	const FPhysicsStanceModifier* StanceModifier = static_cast<const FPhysicsStanceModifier*>(FindMovementModifier(StanceModifierHandle));
	if (!StanceModifier)
	{
		StanceModifier = FindMovementModifierByType<FPhysicsStanceModifier>();
	}

	const bool bIsCrouching = HasGameplayTag(Mover_IsCrouching, true);
	bool bStanceChanged = false;

	FPhysicsStanceModifier::OnPostSimulationTick(StanceModifier, this, UpdatedCompAsPrimitive, bIsCrouching, bStancePostProcessed, bStanceChanged);

	if (bStanceChanged && bIsCrouching)
	{
		OnStanceChanged.Broadcast(EStanceMode::Invalid, EStanceMode::Crouch);
	}
	else if (bStanceChanged && !bIsCrouching)
	{
		OnStanceChanged.Broadcast(EStanceMode::Crouch, EStanceMode::Invalid);
	}
}