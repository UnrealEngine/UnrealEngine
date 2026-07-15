// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UCascadeConvEmitterContext;
class UDistribution;

namespace CascadeConvMeshRotation
{
	/**
	 * Ensure the UpdateMeshOrientationEuler module + the MeshRotationRate(Base) particle attributes exist.
	 * StartRotationRateDistribution may be null (used by the rate-over-life/multiply-life modules that run standalone).
	 */
	void EnsureMeshOrientationModules(UCascadeConvEmitterContext* Emitter, UDistribution* StartRotationRateDistribution);

	/**
	 * Build an initial mesh orientation from a Cascade Roll(X)/Pitch(Y)/Yaw(Z) distribution and compose it into
	 * Particles.MeshOrientation on spawn, matching Cascade's FRotator::MakeFromEuler convention via MakeQuaternion.
	 * bNormalizedAngle: true for the MeshRotation module's 0-1 StartRotation, false (degrees) for the mesh typedata's
	 * RollPitchYawRange. bInheritParent multiplies in the owner's rotation.
	 */
	void ApplyInitialMeshOrientation(UCascadeConvEmitterContext* Emitter, UDistribution* RollPitchYaw, bool bNormalizedAngle, bool bInheritParent);
}
