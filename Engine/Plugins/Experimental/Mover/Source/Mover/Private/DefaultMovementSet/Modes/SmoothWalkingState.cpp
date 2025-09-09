// Copyright Epic Games, Inc. All Rights Reserved.

#include "SmoothWalkingState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SmoothWalkingState)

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
	Ar << SpringVelocity;
	Ar << SpringAcceleration;
	Ar << IntermediateVelocity;
	Ar << IntermediateFacing;
	Ar << IntermediateAngularVelocity;
	Ar << CurrentAngularVelocity;

	return bSuccess;
}

void FSmoothWalkingState::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);

	Out.Appendf("SpringVelocity=%s SpringAcceleration=%s IntVel=%s IntFac=%s IntAng=%s AngVel=%s\n",
		*SpringVelocity.ToCompactString(),
		*SpringAcceleration.ToCompactString(),
		*IntermediateVelocity.ToCompactString(),
		*IntermediateFacing.ToString(), 
		*IntermediateAngularVelocity.ToString(),  
		*CurrentAngularVelocity.ToCompactString());
}

bool FSmoothWalkingState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FSmoothWalkingState* AuthoritySpringState = static_cast<const FSmoothWalkingState*>(&AuthorityState);

	return (!(SpringVelocity - AuthoritySpringState->SpringVelocity).IsNearlyZero() ||
			!(SpringAcceleration - AuthoritySpringState->SpringAcceleration).IsNearlyZero() ||
			!(IntermediateVelocity - AuthoritySpringState->IntermediateVelocity).IsNearlyZero() ||
			 (IntermediateFacing.AngularDistance(AuthoritySpringState->IntermediateFacing) > UE_SMALL_NUMBER ||
			!(IntermediateAngularVelocity - AuthoritySpringState->IntermediateAngularVelocity).IsNearlyZero() ||
			!(CurrentAngularVelocity - AuthoritySpringState->CurrentAngularVelocity).IsNearlyZero()));
}


void FSmoothWalkingState::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	const FSmoothWalkingState* FromState = static_cast<const FSmoothWalkingState*>(&From);
	const FSmoothWalkingState* ToState   = static_cast<const FSmoothWalkingState*>(&To);

	SpringVelocity = FMath::Lerp(FromState->SpringVelocity, ToState->SpringVelocity, Pct);
	SpringAcceleration = FMath::Lerp(FromState->SpringAcceleration, ToState->SpringAcceleration, Pct);
	IntermediateVelocity = FMath::Lerp(FromState->IntermediateVelocity, ToState->IntermediateVelocity, Pct);
	IntermediateFacing = FQuat::Slerp(FromState->IntermediateFacing, ToState->IntermediateFacing, Pct);
	IntermediateAngularVelocity = FMath::Lerp(FromState->IntermediateAngularVelocity, ToState->IntermediateAngularVelocity, Pct);
	CurrentAngularVelocity = FMath::Lerp(FromState->CurrentAngularVelocity, ToState->CurrentAngularVelocity, Pct);
}
