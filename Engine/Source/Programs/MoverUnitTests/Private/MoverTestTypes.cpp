// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoverTestTypes.h"

const FName MoveForwardModeName = TEXT("MoveForward");
const FName TurnClockwiseModeName = TEXT("TurnClockwise");


FMoverDataStructBase* FTestMoveInputs::Clone() const
{
	FTestMoveInputs* CopyPtr = new FTestMoveInputs(*this);
	return CopyPtr;
}

bool FTestMoveInputs::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Super::NetSerialize(Ar, Map, bOutSuccess);

	Ar << WantsToMovePct;
	Ar << WantsToTurnPct;

	bOutSuccess = true;
	return true;
}

void FTestMoveInputs::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);
	Out.Appendf("WantsToMovePct: %.3f, WantsToTurnPct: %.3f\n", WantsToMovePct, WantsToTurnPct);
}

bool FTestMoveInputs::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FTestMoveInputs& TypedAuthority = static_cast<const FTestMoveInputs&>(AuthorityState);
	return *this != TypedAuthority;
}

void FTestMoveInputs::Interpolate(const FMoverDataStructBase& From, const FMoverDataStructBase& To, float Pct)
{
	const FTestMoveInputs& TypedFrom = static_cast<const FTestMoveInputs&>(From);
	const FTestMoveInputs& TypedTo = static_cast<const FTestMoveInputs&>(To);

	// Linear interpolation between the two values for both float fields
	WantsToMovePct = FMath::Lerp(TypedFrom.WantsToMovePct, TypedTo.WantsToMovePct, Pct);
	WantsToTurnPct = FMath::Lerp(TypedFrom.WantsToTurnPct, TypedTo.WantsToTurnPct, Pct);
}

void FTestMoveInputs::Merge(const FMoverDataStructBase& From)
{
	const FTestMoveInputs& TypedFrom = static_cast<const FTestMoveInputs&>(From);
	// Merge takes the maximum magnitude for each independent input
	if (FMath::Abs(TypedFrom.WantsToMovePct) > FMath::Abs(WantsToMovePct))
	{
		WantsToMovePct = TypedFrom.WantsToMovePct;
	}
	if (FMath::Abs(TypedFrom.WantsToTurnPct) > FMath::Abs(WantsToTurnPct))
	{
		WantsToTurnPct = TypedFrom.WantsToTurnPct;
	}
}

void FTestMoveInputs::Decay(float DecayAmount)
{
	// DecayAmount is a proportional multiplier rather than an absolute decrement - 10% decay arrives
	// as 0.1 - so scale the inputs instead of stepping them towards zero. Matches how
	// FCharacterDefaultInputs decays its MoveInput.
	WantsToMovePct *= (1.0f - DecayAmount);
	WantsToTurnPct *= (1.0f - DecayAmount);
}
