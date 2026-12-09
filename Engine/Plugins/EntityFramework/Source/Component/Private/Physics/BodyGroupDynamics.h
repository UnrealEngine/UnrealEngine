// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Chaos/Core.h"
#include "Containers/ArrayView.h"

/**
 * Calculations that treat a group of physics bodies as one aggregate body: a single body with their total mass,
 * combined center of mass and combined inertia.
 *
 * The has_dynamics functions use these for a mesh part with more than one physics body. Each function reads or
 * changes the motion of the aggregate body. The functions apply only the change that a call causes, and not the
 * forces that keep moving bodies together. Bodies that are not joined then move apart over time, but the
 * instantaneous result is the same as for the aggregate body.
 */
namespace verse::BodyGroupDynamics
{
	/** The state of one body in a group */
	struct FBodyState
	{
		double Mass = 0.0;
		FVector CenterOfMass = FVector::ZeroVector;
		FVector LinearVelocity = FVector::ZeroVector;
		FVector AngularVelocity = FVector::ZeroVector;

		/**
		 * Inertia tensor about the center of mass of the body, in world space. CalculateGroupState only reads this
		 * with ERequiredGroupState::LinearAndAngular.
		 */
		Chaos::FMatrix33 WorldInertia = Chaos::FMatrix33(0.0, 0.0, 0.0);
	};

	/** The values of the aggregate body that a caller needs */
	enum class ERequiredGroupState
	{
		/** The total mass, center of mass and linear velocity */
		Linear,

		/** The Linear values, and also the inertia and angular velocity. These cost much more to calculate. */
		LinearAndAngular
	};

	/** 
	 * The state of the aggregate body of a group. Note that calculation of the group state may only be 
	 * partial, so users should make sure they know how it has been calculated. 
	 */
	struct FGroupState
	{
		/**
		 * True if the total mass is finite and more than the minimum that Chaos::CombineWorldSpace accepts.
		 * CenterOfMass and LinearVelocity are only valid if this is true.
		 */
		bool bHasValidMass = false;

		/**
		 * True if bHasValidMass is true and the combined inertia tensor is far enough from singular to invert
		 * accurately, relative to its own scale. AngularVelocity and InverseInertia are only valid if this is true.
		 */
		bool bHasValidInertia = false;

		double TotalMass = 0.0;

		/** The combined center of mass of the bodies */
		FVector CenterOfMass = FVector::ZeroVector;

		/** The velocity of the combined center of mass. This is the mass-weighted mean of the body velocities. */
		FVector LinearVelocity = FVector::ZeroVector;

		/**
		 * The total angular momentum about the combined center of mass, multiplied by the inverse of the combined
		 * inertia tensor. If the bodies move together rigidly, this is the angular velocity that they share.
		 */
		FVector AngularVelocity = FVector::ZeroVector;

		/** The inverse of the combined inertia tensor about the combined center of mass, in world space */
		Chaos::FMatrix33 InverseInertia = Chaos::FMatrix33(0.0, 0.0, 0.0);
	};

	/**
	 * A linear and an angular value for one body. Depending on the function, this is a velocity change, an impulse,
	 * or a force and a torque.
	 */
	struct FBodyLinearAngular
	{
		FVector Linear = FVector::ZeroVector;
		FVector Angular = FVector::ZeroVector;
	};

	/**
	 * Calculates the state of the aggregate body of Bodies. With ERequiredGroupState::Linear, only the linear values
	 * are calculated: bHasValidInertia is false, and the angular values are not set.
	 */
	FGroupState CalculateGroupState(TConstArrayView<FBodyState> Bodies, ERequiredGroupState RequiredState);

	/**
	 * Calculates the velocity change for each body that makes the linear velocity of the group equal to NewVelocity.
	 * Every body gets the same change, so the angular velocity of the group and the motion of the bodies relative to
	 * each other do not change.
	 * Requires Group.bHasValidMass. OutVelocityChanges must have one element for each body.
	 */
	void CalculateSetLinearVelocity(
		TConstArrayView<FBodyState> Bodies, const FGroupState& Group, const FVector& NewVelocity,
		TArrayView<FBodyLinearAngular> OutVelocityChanges);

	/**
	 * Calculates the velocity change for each body that makes the angular velocity of the group equal to
	 * NewAngularVelocity. The change is a rotation of the aggregate body about the combined center of mass, so the
	 * linear velocity of the group and the motion of the bodies relative to each other do not change.
	 * Requires Group.bHasValidInertia. OutVelocityChanges must have one element for each body.
	 */
	void CalculateSetAngularVelocity(
		TConstArrayView<FBodyState> Bodies, const FGroupState& Group, const FVector& NewAngularVelocity,
		TArrayView<FBodyLinearAngular> OutVelocityChanges);

	/**
	 * Divides a linear impulse or force that acts at the combined center of mass between the bodies. Each body gets a
	 * share in proportion to its mass, so every body gets the same change in velocity (or acceleration), and the group
	 * does not start to rotate.
	 * Requires Group.bHasValidMass. OutPerBody must have one element for each body. The Angular members are zero.
	 */
	void DistributeLinear(
		TConstArrayView<FBodyState> Bodies, const FGroupState& Group, const FVector& Value,
		TArrayView<FBodyLinearAngular> OutPerBody);

	/**
	 * Divides an angular impulse or torque that acts on the group between the bodies. Each body gets the angular and
	 * linear values that give it the motion it would have as part of the aggregate body. The linear values add up to
	 * zero, so the combined center of mass does not accelerate.
	 * For a torque, the result is the change in acceleration that the torque causes. It does not include terms that
	 * depend on the existing angular velocity (centripetal and gyroscopic), because those terms do not depend on the
	 * torque.
	 * Requires Group.bHasValidInertia. OutPerBody must have one element for each body.
	 */
	void DistributeAngular(
		TConstArrayView<FBodyState> Bodies, const FGroupState& Group, const FVector& Value,
		TArrayView<FBodyLinearAngular> OutPerBody);

	/**
	 * Divides a linear impulse or force that acts at Position between the bodies. This is the same as the value acting
	 * at the combined center of mass (see DistributeLinear), plus the angular impulse or torque that it causes about the
	 * combined center of mass (see DistributeAngular). Position can be anywhere, and does not have to be on a body.
	 * Requires Group.bHasValidInertia. OutPerBody must have one element for each body.
	 */
	void DistributeLinearAtPosition(
		TConstArrayView<FBodyState> Bodies, const FGroupState& Group, const FVector& Value, const FVector& Position,
		TArrayView<FBodyLinearAngular> OutPerBody);

	/**
	 * Returns the velocity of the point of the aggregate body that is at Position. This is the linear velocity of the
	 * group, plus the velocity that the angular velocity of the group gives to that point.
	 * Requires Group.bHasValidInertia.
	 */
	FVector CalculateVelocityAtPosition(const FGroupState& Group, const FVector& Position);
}
