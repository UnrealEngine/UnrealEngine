// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Physics/BodyGroupDynamics.h"

#include "Chaos/MassProperties.h"

namespace verse::BodyGroupDynamics
{
	namespace
	{
		// The minimum ratio of the determinant of an inertia tensor to the cube of its trace, for the tensor to be
		// inverted. For principal moments a >= b >= c, the ratio is abc / (a + b + c)^3. It does not depend on the
		// scale of the tensor, and if c is much smaller than the other moments, it is approximately proportional to
		// c / a. The ratio from rounding error in a tensor that is singular is several orders of magnitude smaller than
		// this, and the ratio for a thin rod (1 m long, 1 mm radius) is several orders of magnitude larger.
		constexpr double MinInertiaDeterminantToTraceCubedRatio = 1e-10;

		// Returns true if Inertia is far enough from singular that its inverse is not dominated by rounding error
		bool CanInvertInertia(const Chaos::FMatrix33& Inertia, double Determinant)
		{
			const double Trace = Inertia.M[0][0] + Inertia.M[1][1] + Inertia.M[2][2];
			if (!(Trace > 0.0) || !FMath::IsFinite(Trace) || !FMath::IsFinite(Determinant))
			{
				return false;
			}
			return Determinant > MinInertiaDeterminantToTraceCubedRatio * Trace * Trace * Trace;
		}
	}

	FGroupState CalculateGroupState(TConstArrayView<FBodyState> Bodies, ERequiredGroupState RequiredState)
	{
		FGroupState Group;

		FVector MassWeightedPositionSum = FVector::ZeroVector;
		FVector MassWeightedVelocitySum = FVector::ZeroVector;
		for (const FBodyState& Body : Bodies)
		{
			Group.TotalMass += Body.Mass;
			MassWeightedPositionSum += Body.Mass * Body.CenterOfMass;
			MassWeightedVelocitySum += Body.Mass * Body.LinearVelocity;
		}

		// CombineWorldSpace raises an ensure and returns placeholder values if the total mass is not more than
		// UE_SMALL_NUMBER (MassProperties.cpp), so this uses the same threshold. It sums the masses in the same order,
		// so the two totals are equal.
		Group.bHasValidMass = Group.TotalMass > UE_SMALL_NUMBER && FMath::IsFinite(Group.TotalMass);
		if (!Group.bHasValidMass)
		{
			return Group;
		}
		Group.CenterOfMass = MassWeightedPositionSum / Group.TotalMass;
		Group.LinearVelocity = MassWeightedVelocitySum / Group.TotalMass;

		if (RequiredState == ERequiredGroupState::Linear)
		{
			return Group;
		}

		// Combined inertia tensor about the combined center of mass, using the parallel axis theorem. The body
		// inertia tensors are already in world space, so each one has the identity rotation of mass. CombineWorldSpace
		// also calculates the combined center of mass in the same way as above.
		// This array uses the default allocator, so it makes a heap allocation on every call, unlike the inline arrays
		// that the callers use. This is because CombineWorldSpace takes a const TArray<FMassProperties>&, which only
		// binds to a default-allocated TArray. If CombineWorldSpace took a TConstArrayView<FMassProperties>, this array
		// could use TInlineAllocator and avoid the allocation for small numbers of bodies.
		TArray<Chaos::FMassProperties> BodyMassProperties;
		BodyMassProperties.Reserve(Bodies.Num());
		for (const FBodyState& Body : Bodies)
		{
			Chaos::FMassProperties& MassProperties = BodyMassProperties.AddDefaulted_GetRef();
			MassProperties.Mass = Body.Mass;
			MassProperties.CenterOfMass = Body.CenterOfMass;
			MassProperties.InertiaTensor = Body.WorldInertia;
		}
		const Chaos::FMassProperties Combined = Chaos::CombineWorldSpace(BodyMassProperties);

		const double Determinant = Combined.InertiaTensor.Determinant();
		if (!CanInvertInertia(Combined.InertiaTensor, Determinant))
		{
			return Group;
		}
		// The inverse of a symmetric matrix is its cofactor matrix divided by its determinant
		Group.InverseInertia = Combined.InertiaTensor.SymmetricCofactorMatrix() * (1.0 / Determinant);

		FVector AngularMomentum = FVector::ZeroVector;
		for (const FBodyState& Body : Bodies)
		{
			const FVector Offset = Body.CenterOfMass - Group.CenterOfMass;
			AngularMomentum += Body.WorldInertia * Body.AngularVelocity
				+ Body.Mass * FVector::CrossProduct(Offset, Body.LinearVelocity - Group.LinearVelocity);
		}
		Group.AngularVelocity = Group.InverseInertia * AngularMomentum;
		Group.bHasValidInertia = true;

		return Group;
	}

	void CalculateSetLinearVelocity(
		TConstArrayView<FBodyState> Bodies, const FGroupState& Group, const FVector& NewVelocity,
		TArrayView<FBodyLinearAngular> OutVelocityChanges)
	{
		check(OutVelocityChanges.Num() == Bodies.Num());
		const FVector VelocityChange = NewVelocity - Group.LinearVelocity;
		for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
		{
			OutVelocityChanges[BodyIndex] = { VelocityChange, FVector::ZeroVector };
		}
	}

	void CalculateSetAngularVelocity(
		TConstArrayView<FBodyState> Bodies, const FGroupState& Group, const FVector& NewAngularVelocity,
		TArrayView<FBodyLinearAngular> OutVelocityChanges)
	{
		check(OutVelocityChanges.Num() == Bodies.Num());
		const FVector AngularVelocityChange = NewAngularVelocity - Group.AngularVelocity;
		for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
		{
			const FVector Offset = Bodies[BodyIndex].CenterOfMass - Group.CenterOfMass;
			OutVelocityChanges[BodyIndex] = {
				FVector::CrossProduct(AngularVelocityChange, Offset), AngularVelocityChange };
		}
	}

	void DistributeLinear(
		TConstArrayView<FBodyState> Bodies, const FGroupState& Group, const FVector& Value,
		TArrayView<FBodyLinearAngular> OutPerBody)
	{
		check(OutPerBody.Num() == Bodies.Num());
		for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
		{
			OutPerBody[BodyIndex] = { Value * (Bodies[BodyIndex].Mass / Group.TotalMass), FVector::ZeroVector };
		}
	}

	void DistributeAngular(
		TConstArrayView<FBodyState> Bodies, const FGroupState& Group, const FVector& Value,
		TArrayView<FBodyLinearAngular> OutPerBody)
	{
		check(OutPerBody.Num() == Bodies.Num());
		// The angular velocity change (for an impulse) or angular acceleration (for a torque) of the group
		const FVector GroupAngularChange = Group.InverseInertia * Value;
		for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
		{
			const FBodyState& Body = Bodies[BodyIndex];
			const FVector Offset = Body.CenterOfMass - Group.CenterOfMass;
			OutPerBody[BodyIndex] = {
				Body.Mass * FVector::CrossProduct(GroupAngularChange, Offset),
				Body.WorldInertia * GroupAngularChange };
		}
	}

	void DistributeLinearAtPosition(
		TConstArrayView<FBodyState> Bodies, const FGroupState& Group, const FVector& Value, const FVector& Position,
		TArrayView<FBodyLinearAngular> OutPerBody)
	{
		check(OutPerBody.Num() == Bodies.Num());
		// The angular impulse or torque that Value causes about the combined center of mass, and the angular velocity
		// change or angular acceleration that this gives the group
		const FVector AngularValue = FVector::CrossProduct(Position - Group.CenterOfMass, Value);
		const FVector GroupAngularChange = Group.InverseInertia * AngularValue;
		for (int32 BodyIndex = 0; BodyIndex < Bodies.Num(); ++BodyIndex)
		{
			// The share of the linear value (as in DistributeLinear), plus the share of the angular value (as in
			// DistributeAngular)
			const FBodyState& Body = Bodies[BodyIndex];
			const FVector Offset = Body.CenterOfMass - Group.CenterOfMass;
			OutPerBody[BodyIndex] = {
				Value * (Body.Mass / Group.TotalMass) + Body.Mass * FVector::CrossProduct(GroupAngularChange, Offset),
				Body.WorldInertia * GroupAngularChange };
		}
	}

	FVector CalculateVelocityAtPosition(const FGroupState& Group, const FVector& Position)
	{
		return Group.LinearVelocity + FVector::CrossProduct(Group.AngularVelocity, Position - Group.CenterOfMass);
	}
}
