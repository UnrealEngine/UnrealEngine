// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/MathFwd.h"

class UCascadeConvEmitterContext;
class UDistribution;
class UParticleModuleTypeDataBase;
struct FFXModuleConverterArgs;

namespace CascadeConvMeshRotation
{
	/**
	 * Cascade draws a camera-facing, axis-locked or PSA_TypeSpecific mesh from its facing and the type data's RollPitchYawRange
	 * only, so Mesh Rotation and Mesh Rotation Rate modules have no effect on it. Returns true, and reports it, when Args' module
	 * should be skipped for that reason.
	 */
	bool SkipForMeshFacing(const FFXModuleConverterArgs& Args);

	/**
	 * True when Args' emitter has an enabled Mesh Rotation Rate module. Cascade then adds the rate to the start rotation's euler
	 * angles, so Mesh Rotation modules feed Particles.CascadeMeshRotationEuler instead of composing a quaternion.
	 */
	bool HasMeshRotationRate(const FFXModuleConverterArgs& Args);

	/**
	 * Ensure the MeshRotationRate(Base) particle attributes exist, and rebuild Particles.MeshOrientation from the integrated
	 * euler at the end of spawn and update. StartRotationRateDistribution may be null (used by the rate-over-life/multiply-life
	 * modules that run standalone).
	 */
	void EnsureMeshOrientationModules(const FFXModuleConverterArgs& Args, UDistribution* StartRotationRateDistribution);

	/**
	 * Add a Mesh Rotation module's normalized StartRotation to Particles.CascadeMeshRotationEuler on spawn, for an emitter where
	 * HasMeshRotationRate. bInheritParent records the owner's rotation to apply over it.
	 */
	void AddStartRotationEuler(UCascadeConvEmitterContext* Emitter, UDistribution* StartRotation, bool bInheritParent);

	/**
	 * Build an initial mesh orientation from a Cascade Roll(X)/Pitch(Y)/Yaw(Z) distribution and compose it into
	 * Particles.MeshOrientation on spawn, matching Cascade's FRotator::MakeFromEuler convention via MakeQuaternion.
	 * bNormalizedAngle: true for the MeshRotation module's 0-1 StartRotation, false (degrees) for the mesh typedata's
	 * RollPitchYawRange. bInheritParent multiplies in the owner's rotation.
	 */
	void ApplyInitialMeshOrientation(UCascadeConvEmitterContext* Emitter, UDistribution* RollPitchYaw, bool bNormalizedAngle, bool bInheritParent);

	/**
	 * Cascade points an axis-locked mesh's X axis down the locked axis, after the type data's pre-rotation. Sets that orientation at
	 * the end of spawn; bPreRotation composes the Particles.MeshOrientation already set by ApplyInitialMeshOrientation.
	 */
	void ApplyLockedAxisOrientation(UCascadeConvEmitterContext* Emitter, const FVector& LockedAxis, bool bPreRotation);

	/** Spin an axis-locked mesh about its locked axis by Particles.SpriteRotation at the end of spawn and update, as Cascade does with a sprite rotation module. */
	void ApplyLockedAxisSpin(const FFXModuleConverterArgs& Args);

	/** The world or local axis a mesh type data locks to, when it is not camera facing; Cascade gives camera facing priority. */
	bool GetLockedAxis(const UParticleModuleTypeDataBase* TypeDataModule, FVector& OutLockedAxis);
}
