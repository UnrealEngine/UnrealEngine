// Copyright Epic Games, Inc. All Rights Reserved.

#include "SmoothWalkingState.h"

UScriptStruct* FSmoothWalkingState::GetScriptStruct() const
{ 
	return StaticStruct(); 
}

FMoverDataStructBase* FSmoothWalkingState::Clone() const
{ 
	return new FSmoothWalkingState(*this); 
}

bool FSmoothWalkingState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	bool bSuccess = Super::NetSerialize(Ar, Map, bOutSuccess);

	// Could be quantized to save bandwidth
	Ar << Accel;
	Ar << IntermediateVelocity;
	Ar << TurningAccel;
	Ar << CurrentAngularVelocity;

	return bSuccess;
}

void FSmoothWalkingState::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);

	Out.Appendf("Accel=%s IntVel=%s TurningAccel=%s AngVel=%s\n", *Accel.ToCompactString(), *IntermediateVelocity.ToCompactString(), *TurningAccel.ToCompactString(), *CurrentAngularVelocity.ToCompactString());
}

bool FSmoothWalkingState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FSmoothWalkingState* AuthoritySpringState = static_cast<const FSmoothWalkingState*>(&AuthorityState);

	return (!(Accel - AuthoritySpringState->Accel).IsNearlyZero() ||
			!(IntermediateVelocity - AuthoritySpringState->IntermediateVelocity).IsNearlyZero() ||
			!(TurningAccel - AuthoritySpringState->TurningAccel).IsNearlyZero() ||
			!(CurrentAngularVelocity - AuthoritySpringState->CurrentAngularVelocity).IsNearlyZero());
}


void FSmoothWalkingState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	const FSmoothWalkingState* FromState = static_cast<const FSmoothWalkingState*>(&From);
	const FSmoothWalkingState* ToState   = static_cast<const FSmoothWalkingState*>(&To);

	Accel = FMath::Lerp(FromState->Accel, ToState->Accel, Pct);
	IntermediateVelocity = FMath::Lerp(FromState->IntermediateVelocity, ToState->IntermediateVelocity, Pct);
	TurningAccel = FMath::Lerp(FromState->TurningAccel, ToState->TurningAccel, Pct);
	CurrentAngularVelocity = FMath::Lerp(FromState->CurrentAngularVelocity, ToState->CurrentAngularVelocity, Pct);
}
