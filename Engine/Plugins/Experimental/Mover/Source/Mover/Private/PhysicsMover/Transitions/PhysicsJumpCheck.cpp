// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsMover/Transitions/PhysicsJumpCheck.h"

#include "Chaos/PhysicsObject.h"
#include "Chaos/PhysicsObjectInternalInterface.h"
#include "DefaultMovementSet/InstantMovementEffects/BasicInstantMovementEffects.h"
#include "MoverComponent.h"
#include "MoveLibrary/FloorQueryUtils.h"

#if WITH_EDITOR
#include "Misc/DataValidation.h"
#endif

namespace Private
{
	static Chaos::FPBDRigidParticleHandle* GetParticleHandleFromComponent(UPrimitiveComponent* PrimComp)
	{
		if (IPhysicsComponent* PhysComp = Cast<IPhysicsComponent>(PrimComp))
		{
			Chaos::FPhysicsObject* PhysicsObject = PhysComp->GetPhysicsObjectByName(NAME_None);
			Chaos::FReadPhysicsObjectInterface_Internal Interface = Chaos::FPhysicsObjectInternalInterface::GetRead();
			return Interface.GetRigidParticle(PhysicsObject);
		}

		return nullptr;
	}

	static void ApplyImpulse(Chaos::FPBDRigidParticleHandle* Particle, const Chaos::FVec3& Impulse, const Chaos::FVec3& Location)
	{
		const Chaos::FVec3 Offset = Location - Particle->GetX();
		Particle->SetW(Particle->GetW() + Particle->InvI() * Offset.Cross(Impulse));
		Particle->SetV(Particle->GetV() + Particle->InvM() * Impulse);
	}
}

UPhysicsJumpCheck::UPhysicsJumpCheck(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	TransitionToMode = DefaultModeNames::Falling;
}

FTransitionEvalResult UPhysicsJumpCheck::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	FTransitionEvalResult EvalResult; 

	const FMoverTickStartData& StartState = Params.StartState;
	const FCharacterDefaultInputs* CharacterInputs = StartState.InputCmd.InputCollection.FindDataByType<FCharacterDefaultInputs>();
	check(CharacterInputs);

	if (CharacterInputs->bIsJumpJustPressed)
	{
		EvalResult.NextMode = TransitionToMode;
	}

	return EvalResult;
}

void UPhysicsJumpCheck::Trigger_Implementation(const FSimulationTickParams& Params)
{
	TSharedPtr<FJumpImpulseEffect> JumpMove = MakeShared<FJumpImpulseEffect>();

	if (UMoverComponent* MoverComp = Params.MovingComps.MoverComponent.Get())
	{
		JumpMove->UpwardsSpeed = JumpUpwardsSpeed;
		Params.MovingComps.MoverComponent->QueueInstantMovementEffect(JumpMove);

		if (FractionalGroundReactionImpulse > 0.0f)
		{
			Chaos::FPBDRigidParticleHandle* CharacterParticle = Private::GetParticleHandleFromComponent(Params.MovingComps.UpdatedPrimitive.Get());
			Chaos::FPBDRigidParticleHandle* GroundParticle = nullptr;
			FHitResult HitResult;
			if (MoverComp->TryGetFloorCheckHitResult(HitResult))
			{
				GroundParticle = Private::GetParticleHandleFromComponent(HitResult.GetComponent());
			}

			if (CharacterParticle && GroundParticle)
			{
				const Chaos::FVec3 Impulse = -FractionalGroundReactionImpulse * CharacterParticle->M() * JumpUpwardsSpeed * MoverComp->GetUpDirection();
				Private::ApplyImpulse(GroundParticle, Impulse, HitResult.ImpactPoint);
			}
		}
	}
}

#if WITH_EDITOR
EDataValidationResult UPhysicsJumpCheck::IsDataValid(FDataValidationContext& Context) const
{
	return Super::IsDataValid(Context);
}
#endif // WITH_EDITOR
