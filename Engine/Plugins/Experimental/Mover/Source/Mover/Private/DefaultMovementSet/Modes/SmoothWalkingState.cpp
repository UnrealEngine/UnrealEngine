// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DefaultMovementSet/Modes/SmoothWalkingState.h"

#include "Engine/NetSerialization.h"
#include "HAL/IConsoleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SmoothWalkingState)

namespace SmoothWalkingStateErrorTolerance
{
	constexpr float VelocityErrorTolerance = 10.f;
	constexpr float AngularVelocityErrorTolerance = 10.f;
	constexpr float AccelerationErrorTolerance = 50.f;
	constexpr float FacingDegreeErrorTolerance = 10.0f;
	constexpr float SpringDirectionDegreeErrorTolerance = 5.0f;
}

namespace UE::Mover::SmoothWalkingState
{
	static bool bCompactNetSerialize = true;
	static FAutoConsoleVariableRef CVarCompactNetSerialize(
		TEXT("mover.SmoothWalking.CompactNetSerialize"),
		bCompactNetSerialize,
		TEXT("FSmoothWalkingState writes a compact format: the spring velocity as a direction, the other velocities and the acceleration quantized ")
		TEXT("to a tenth of a unit, and the facing spring only when the mode uses a double spring. ShouldReconcile then compares only what the ")
		TEXT("mode reads, with the intermediate angular velocity in degrees per second. 0 writes and compares the full precision format. ")
		TEXT("Each state records which format it holds, so a reader handles either. Applies to every user of the state, ChaosMover smooth ")
		TEXT("walking included."));
}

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

	// Which format follows
	uint8 bCompact = (Ar.IsSaving() && UE::Mover::SmoothWalkingState::bCompactNetSerialize) ? 1 : 0;
	Ar.SerializeBits(&bCompact, 1);

	if (!bCompact)
	{
		Ar << SpringVelocity;
		Ar << SpringAcceleration;
		Ar << IntermediateVelocity;
		Ar << IntermediateFacing;
		Ar << IntermediateAngularVelocity;

		if (Ar.IsLoading())
		{
			bUsesFacingSpring = true;
			bHoldsCompactFormat = false;
		}
		bOutSuccess = bSuccess && !Ar.IsError();
		return bOutSuccess;
	}

	// A tenth of a unit, a hundred times finer than the velocity tolerance and five hundred times finer than the acceleration one
	bSuccess &= SerializePackedVector<10, 16>(SpringAcceleration, Ar);
	bSuccess &= SerializePackedVector<10, 16>(IntermediateVelocity, Ar);

	// The spring velocity as a direction, about a tenth of a degree per component: the mode reads it only through the cosine between the
	// spring's last velocity and the velocity actually reached, so its length carries nothing
	FVector SpringDirection = Ar.IsSaving() ? SpringVelocity.GetSafeNormal() : FVector::ZeroVector;
	uint8 bHasSpringDirection = (Ar.IsSaving() && !SpringDirection.IsZero()) ? 1 : 0;
	Ar.SerializeBits(&bHasSpringDirection, 1);
	if (bHasSpringDirection)
	{
		bSuccess &= SerializeFixedVector<1, 10>(SpringDirection, Ar);
	}
	if (Ar.IsLoading())
	{
		SpringVelocity = bHasSpringDirection ? SpringDirection : FVector::ZeroVector;
	}

	uint8 bFacingSpring = bUsesFacingSpring ? 1 : 0;
	Ar.SerializeBits(&bFacingSpring, 1);
	if (bFacingSpring)
	{
		FRotator Facing = Ar.IsSaving() ? IntermediateFacing.Rotator() : FRotator::ZeroRotator;
		Facing.SerializeCompressedShort(Ar);
		// Radians per second, so a hundredth: about half a degree per second
		bSuccess &= SerializePackedVector<100, 16>(IntermediateAngularVelocity, Ar);
		if (Ar.IsLoading())
		{
			IntermediateFacing = Facing.Quaternion();
		}
	}
	else if (Ar.IsLoading())
	{
		IntermediateFacing = FQuat::Identity;
		IntermediateAngularVelocity = FVector::ZeroVector;
	}
	if (Ar.IsLoading())
	{
		bUsesFacingSpring = bFacingSpring != 0;
		bHoldsCompactFormat = true;
	}

	bOutSuccess = bSuccess && !Ar.IsError();
	return bOutSuccess;
}

void FSmoothWalkingState::ToString(FAnsiStringBuilderBase& Out) const
{
	Super::ToString(Out);

	Out.Appendf("SpringVelocity=%s SpringAcceleration=%s IntVel=%s IntFac=%s IntAng=%s FacingSpring=%d Compact=%d\n",
		*SpringVelocity.ToCompactString(),
		*SpringAcceleration.ToCompactString(),
		*IntermediateVelocity.ToCompactString(),
		*IntermediateFacing.ToString(),
		*IntermediateAngularVelocity.ToString(),
		bUsesFacingSpring ? 1 : 0,
		bHoldsCompactFormat ? 1 : 0);
}

bool FSmoothWalkingState::ShouldReconcile(const FMoverDataStructBase& AuthorityState) const
{
	const FSmoothWalkingState* AuthoritySpringState = static_cast<const FSmoothWalkingState*>(&AuthorityState);

	// An authority state received in the compact format holds only what that format carries, whatever the local setting
	if (!UE::Mover::SmoothWalkingState::bCompactNetSerialize && !AuthoritySpringState->bHoldsCompactFormat)
	{
		return (!(SpringVelocity - AuthoritySpringState->SpringVelocity).IsNearlyZero(SmoothWalkingStateErrorTolerance::VelocityErrorTolerance) ||
				!(SpringAcceleration - AuthoritySpringState->SpringAcceleration).IsNearlyZero(SmoothWalkingStateErrorTolerance::AccelerationErrorTolerance) ||
				!(IntermediateVelocity - AuthoritySpringState->IntermediateVelocity).IsNearlyZero(SmoothWalkingStateErrorTolerance::VelocityErrorTolerance) ||
				 (FMath::RadiansToDegrees(IntermediateFacing.AngularDistance(AuthoritySpringState->IntermediateFacing)) > SmoothWalkingStateErrorTolerance::FacingDegreeErrorTolerance ||
				!(IntermediateAngularVelocity - AuthoritySpringState->IntermediateAngularVelocity).IsNearlyZero(SmoothWalkingStateErrorTolerance::AngularVelocityErrorTolerance)));
	}

	// The mode reads the spring velocity only through its direction
	const FVector SpringDirection = SpringVelocity.GetSafeNormal();
	const FVector AuthoritySpringDirection = AuthoritySpringState->SpringVelocity.GetSafeNormal();
	if (SpringDirection.IsZero() != AuthoritySpringDirection.IsZero())
	{
		return true;
	}
	if (!SpringDirection.IsZero()
		&& FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(SpringDirection.Dot(AuthoritySpringDirection), -1.0, 1.0))) > SmoothWalkingStateErrorTolerance::SpringDirectionDegreeErrorTolerance)
	{
		return true;
	}

	if (!(SpringAcceleration - AuthoritySpringState->SpringAcceleration).IsNearlyZero(SmoothWalkingStateErrorTolerance::AccelerationErrorTolerance)
		|| !(IntermediateVelocity - AuthoritySpringState->IntermediateVelocity).IsNearlyZero(SmoothWalkingStateErrorTolerance::VelocityErrorTolerance))
	{
		return true;
	}

	// The facing spring is read only with a double spring
	if (!bUsesFacingSpring || !AuthoritySpringState->bUsesFacingSpring)
	{
		return false;
	}
	return FMath::RadiansToDegrees(IntermediateFacing.AngularDistance(AuthoritySpringState->IntermediateFacing)) > SmoothWalkingStateErrorTolerance::FacingDegreeErrorTolerance
		|| !FMath::RadiansToDegrees(IntermediateAngularVelocity - AuthoritySpringState->IntermediateAngularVelocity).IsNearlyZero(SmoothWalkingStateErrorTolerance::AngularVelocityErrorTolerance);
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
	bUsesFacingSpring = ToState->bUsesFacingSpring;
	bHoldsCompactFormat = ToState->bHoldsCompactFormat;
}
