// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsMover/MovementModifiers/PhysicsStanceModifier.h"

#include "Components/CapsuleComponent.h"
#include "DefaultMovementSet/Settings/StanceSettings.h"
#include "MoveLibrary/MovementUtils.h"
#include "PhysicsMover/Modes/PhysicsDrivenWalkingMode.h"
#include "PhysicsMover/Modes/PhysicsDrivenFallingMode.h"


void FPhysicsStanceModifier::AdjustCapsule(UMoverComponent* MoverComp, float OldHalfHeight, float NewHalfHeight, float NewEyeHeight)
{
	const float HalfHeightDifference = FMath::Abs(NewHalfHeight - OldHalfHeight);
	const bool bExpanding = OldHalfHeight < NewHalfHeight;

	// Adjust the TargetHeight of all the relevant MovementModes
	UpdateTargetHeight<UPhysicsDrivenWalkingMode>(MoverComp, OldHalfHeight, NewHalfHeight);
	UpdateTargetHeight<UPhysicsDrivenFallingMode>(MoverComp, OldHalfHeight, NewHalfHeight);
}

void FPhysicsStanceModifier::OnPostSimulationTick(const FStanceModifier* Modifier, UMoverComponent* MoverComp, UPrimitiveComponent* UpdatedPrimitive,  bool bIsCrouching, bool& bPostProcessed, OUT bool& bStanceChanged)
{
	if(const UStanceSettings* StanceSettings = MoverComp->FindSharedSettings<UStanceSettings>())
	{
		if (UCapsuleComponent* CapsuleComponent = Cast<UCapsuleComponent>(UpdatedPrimitive))
		{
			const UCapsuleComponent* OriginalCapsule = UMovementUtils::GetOriginalComponentType<UCapsuleComponent>(MoverComp->GetOwner());

			if (OriginalCapsule)
			{
				if (Modifier && bIsCrouching && !bPostProcessed) // Crouching
				{
					const float OldHalfHeight = OriginalCapsule->GetScaledCapsuleHalfHeight();
					const float NewHalfHeight = StanceSettings->CrouchHalfHeight;
					const float HalfHeightDifference = NewHalfHeight - OldHalfHeight;
					const float ColliderOffset = -MoverComp->GetPrimaryVisualComponent()->GetRelativeLocation().Z - OldHalfHeight;
	
					CapsuleComponent->SetCapsuleSize(CapsuleComponent->GetUnscaledCapsuleRadius(), NewHalfHeight);
					MoverComp->GetPrimaryVisualComponent()->SetRelativeLocation(-(NewHalfHeight + ColliderOffset) * MoverComp->GetUpDirection());
	
					bStanceChanged = true;
					bPostProcessed = true;
				}
				else if (!Modifier && !bIsCrouching && bPostProcessed) // Uncrouching
				{
					const float OldHalfHeight = StanceSettings->CrouchHalfHeight;
					const float NewHalfHeight = OriginalCapsule->GetScaledCapsuleHalfHeight();
					const float HalfHeightDifference = NewHalfHeight - OldHalfHeight;
					const float ColliderOffset = -MoverComp->GetPrimaryVisualComponent()->GetRelativeLocation().Z - OldHalfHeight;
	
					CapsuleComponent->SetCapsuleSize(CapsuleComponent->GetUnscaledCapsuleRadius(), NewHalfHeight);
					MoverComp->GetPrimaryVisualComponent()->SetRelativeLocation(-(NewHalfHeight + ColliderOffset) * MoverComp->GetUpDirection());
	
					bStanceChanged = true;
					bPostProcessed = false;
				}
			}
		}
	}
}

FMovementModifierBase* FPhysicsStanceModifier::Clone() const
{
	FPhysicsStanceModifier* CopyPtr = new FPhysicsStanceModifier(*this);
	return CopyPtr;
}

void FPhysicsStanceModifier::NetSerialize(FArchive& Ar)
{
	Super::NetSerialize(Ar);
}

UScriptStruct* FPhysicsStanceModifier::GetScriptStruct() const
{
	return FPhysicsStanceModifier::StaticStruct();
}

FString FPhysicsStanceModifier::ToSimpleString() const
{
	return FString::Printf(TEXT("Physics Based Stance Modifier"));
}

void FPhysicsStanceModifier::AddReferencedObjects(FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(Collector);
}
