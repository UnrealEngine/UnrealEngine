// Copyright Epic Games, Inc. All Rights Reserved.

#include "SpringWalkingState.h"

UScriptStruct* FMoverSpringState::GetScriptStruct() const
{ 
	return StaticStruct(); 
}

FMoverDataStructBase* FMoverSpringState::Clone() const
{ 
	return new FMoverSpringState(*this); 
}

bool FMoverSpringState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	bool bSuccess = Super::NetSerialize(Ar, Map, bOutSuccess);

	// Could be quantized to save bandwidth
	Ar << CurrentVelocity;
	Ar << CurrentAccel;
	Ar << CurrentAngularVelocity;

	return bSuccess;
}

void FMoverSpringState::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);

	Out.Appendf("Vel=%s Accel=%s AngVel=%s\n", *CurrentVelocity.ToCompactString(), *CurrentAccel.ToCompactString(), *CurrentAngularVelocity.ToCompactString());
}

bool FMoverSpringState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FMoverSpringState* AuthoritySpringState = static_cast<const FMoverSpringState*>(&AuthorityState);

	return (!(CurrentVelocity - AuthoritySpringState->CurrentVelocity).IsNearlyZero() ||
			!(CurrentAccel - AuthoritySpringState->CurrentAccel).IsNearlyZero() ||
			!(CurrentAngularVelocity - AuthoritySpringState->CurrentAngularVelocity).IsNearlyZero());
}


void FMoverSpringState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	const FMoverSpringState* FromState = static_cast<const FMoverSpringState*>(&From);
	const FMoverSpringState* ToState   = static_cast<const FMoverSpringState*>(&To);

	CurrentVelocity        = FMath::Lerp(FromState->CurrentVelocity, ToState->CurrentVelocity, Pct);
	CurrentAccel           = FMath::Lerp(FromState->CurrentAccel, ToState->CurrentAccel, Pct);
	CurrentAngularVelocity = FMath::Lerp(FromState->CurrentAngularVelocity, ToState->CurrentAngularVelocity, Pct);
}
