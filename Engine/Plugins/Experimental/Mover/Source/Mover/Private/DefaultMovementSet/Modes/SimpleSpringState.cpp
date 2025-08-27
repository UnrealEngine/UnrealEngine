// Copyright Epic Games, Inc. All Rights Reserved.

#include "SimpleSpringState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SimpleSpringState)

UScriptStruct* FSimpleSpringState::GetScriptStruct() const
{ 
	return StaticStruct(); 
}

FMoverDataStructBase* FSimpleSpringState::Clone() const
{ 
	return new FSimpleSpringState(*this); 
}

bool FSimpleSpringState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	bool bSuccess = Super::NetSerialize(Ar, Map, bOutSuccess);

	// Could be quantized to save bandwidth
	Ar << CurrentVelocity;
	Ar << CurrentAccel;
	Ar << CurrentAngularVelocity;

	return bSuccess;
}

void FSimpleSpringState::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);

	Out.Appendf("Vel=%s Accel=%s AngVel=%s\n", *CurrentVelocity.ToCompactString(), *CurrentAccel.ToCompactString(), *CurrentAngularVelocity.ToCompactString());
}

bool FSimpleSpringState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FSimpleSpringState* AuthoritySpringState = static_cast<const FSimpleSpringState*>(&AuthorityState);

	return (!(CurrentVelocity - AuthoritySpringState->CurrentVelocity).IsNearlyZero() ||
			!(CurrentAccel - AuthoritySpringState->CurrentAccel).IsNearlyZero() ||
			!(CurrentAngularVelocity - AuthoritySpringState->CurrentAngularVelocity).IsNearlyZero());
}


void FSimpleSpringState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	const FSimpleSpringState* FromState = static_cast<const FSimpleSpringState*>(&From);
	const FSimpleSpringState* ToState   = static_cast<const FSimpleSpringState*>(&To);

	CurrentVelocity        = FMath::Lerp(FromState->CurrentVelocity, ToState->CurrentVelocity, Pct);
	CurrentAccel           = FMath::Lerp(FromState->CurrentAccel, ToState->CurrentAccel, Pct);
	CurrentAngularVelocity = FMath::Lerp(FromState->CurrentAngularVelocity, ToState->CurrentAngularVelocity, Pct);
}
