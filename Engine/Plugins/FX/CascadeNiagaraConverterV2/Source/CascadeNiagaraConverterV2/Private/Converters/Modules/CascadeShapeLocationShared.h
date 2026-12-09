// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

class UCascadeConvEmitterContext;
class UCascadeConvScriptContext;
class UCascadeConvScriptInput;
class UDistribution;
class UParticleModuleRequired;

namespace CascadeConvShapeLocation
{
	/**
	 * Find or add the Shape Location spawn module, giving every additional shape module (a second Sphere, a Cylinder
	 * after a Sphere, ...) its own instance instead of collapsing onto the last one. Sphere and cylinder share the chain
	 * key, so mixed shapes chain too. Shape Origin links to the running Particles.Position so each instance adds its
	 * shape vector on top of the emitter origin and earlier location modules, matching Cascade's additive location
	 * modules. Chained instances opt out of stack-dependency fixup to keep authored order.
	 */
	UCascadeConvScriptContext* AddShapeLocationScript(UCascadeConvEmitterContext* Emitter);

	/**
	 * Rotate the shape's spawn offset by the Required module's EmitterRotation: Particles.Position += LocalToSim(R*V - V),
	 * where V is Particles.ShapeLocation.ShapeVector. Call after the shape module is configured. No-op without rotation.
	 * Do not combine with ApplyAxisRestrictionFold, which applies the rotation to the folded vector itself.
	 */
	void ApplyEmitterRotation(UCascadeConvEmitterContext* Emitter, UCascadeConvScriptContext* ShapeScript, const UParticleModuleRequired* Required);

	/**
	 * Fold Particles.ShapeLocation.ShapeVector into the octant selected by Cascade's Positive/Negative XYZ flags, then
	 * shift Particles.Position by the delta. Per axis: both checked -> keep; positive only -> +|c|; negative only ->
	 * -|c|; neither -> 0. Keeps every particle at uniform density (unlike hemisphere/hemicircle restriction) and is
	 * exact for local-space emitters, since the shape vector is in simulation space aligned with the emitter's axes.
	 * Shared by the sphere and cylinder location converters. Call after the ShapeLocation module is configured.
	 * With a Required module EmitterRotation the shift becomes LocalToSim(R*Folded - V), so the restricted shape is rotated.
	 * With a StartLocation offset (prepared shared, see PrepareShapeOffset) only V - Offset is folded and the offset is added
	 * back, so a restricted axis keeps the offset like Cascade.
	 * With bForVelocity the folded V - Offset is stored in an attribute and returned linked, to use instead of
	 * BuildRadialVelocityVector so velocity follows the restricted direction like Cascade. Otherwise returns null.
	 */
	UCascadeConvScriptInput* ApplyAxisRestrictionFold(UCascadeConvEmitterContext* Emitter, UCascadeConvScriptContext* ShapeScript, const UParticleModuleRequired* Required, bool bHasOffset, bool bForVelocity, bool PX, bool NX, bool PY, bool NY, bool PZ, bool NZ);

	/** Pack Cascade's Positive/Negative XYZ flags into the Niagara sphere axis mask (bits +X, -X, +Y, -Y, +Z, -Z). */
	uint8 MakeSphereAxisMask(bool PX, bool NX, bool PY, bool NY, bool PZ, bool NZ);

	/**
	 * Build the radial-velocity base vector from Particles.ShapeLocation.ShapeVector, emulating the old converter's
	 * "Fix Shape Vector" module. Computes ShapeVector - Offset (via a Subtract_Vector dynamic input), removing the
	 * shape-location Offset baked into ShapeVector so the velocity is relative to the shape centre, not the offset origin.
	 * The result is in the emitter's local frame (a world-space emitter's simulation-space ShapeVector is brought back
	 * first): the caller applies any cylinder up-axis mask and VelocityScale, then TransformLocalToSimulation, and must set
	 * Add Velocity's Rotation Coordinate Space to Simulation so it is not rotated again. OffsetInput is the same StartLocation offset fed to the
	 * ShapeLocation module; pass null when there is no offset, in which case ShapeVector is returned unchanged.
	 */
	UCascadeConvScriptInput* BuildRadialVelocityVector(UCascadeConvScriptContext* ShapeScript, UCascadeConvScriptInput* OffsetInput, bool bLocalSpace);

	/** The prepared StartLocation offset inputs: one to feed the shape module, one for the velocity fix. Both null = no offset. */
	struct FShapeOffset
	{
		UCascadeConvScriptInput* ModuleOffset = nullptr;
		UCascadeConvScriptInput* VelocityOffset = nullptr;
	};

	/**
	 * Prepare the Cascade StartLocation offset. Call this BEFORE AddShapeLocationScript so any offset Set is ordered ahead
	 * of the shape module in the spawn stack (the module reads it, so it must be written first).
	 *
	 * When bShared is true (shape velocity or an axis fold also reads it), the offset distribution is evaluated once and
	 * stored in a shared Particles.ShapeLocationOffset attribute (its Set is emitted here, before the shape module); both
	 * returned inputs link to that attribute, so the shape module and the velocity's FixShapeVector removal share the same
	 * value — including curve data, with no duplication. When false, ModuleOffset is the distribution fed straight in and
	 * VelocityOffset is null. Both null when there is no offset. Pass ModuleOffset to ApplyShapeOffset, VelocityOffset to
	 * BuildRadialVelocityVector.
	 */
	FShapeOffset PrepareShapeOffset(UCascadeConvEmitterContext* Emitter, UDistribution* StartLocation, bool bShared);

	/** Apply a prepared offset to the shape module (Offset Mode = Default, Offset Coordinate Space = Local). No-op if none. */
	void ApplyShapeOffset(UCascadeConvScriptContext* ShapeScript, const FShapeOffset& Offset);
}
