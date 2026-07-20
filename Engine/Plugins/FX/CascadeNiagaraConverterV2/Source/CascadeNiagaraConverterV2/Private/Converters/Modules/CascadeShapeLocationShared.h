// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UCascadeConvEmitterContext;
class UCascadeConvScriptContext;

namespace CascadeConvShapeLocation
{
	/**
	 * Find or add the Shape Location spawn module, giving every additional shape module (a second Sphere, a Cylinder
	 * after a Sphere, ...) its own instance instead of collapsing onto the last one. Sphere and cylinder share the chain
	 * key, so mixed shapes chain too; each instance adds its shape vector to Particles.Position, matching Cascade's
	 * additive location modules. Chained instances opt out of stack-dependency fixup to keep authored order.
	 */
	UCascadeConvScriptContext* AddShapeLocationScript(UCascadeConvEmitterContext* Emitter);

	/**
	 * Fold Particles.ShapeLocation.ShapeVector into the octant selected by Cascade's Positive/Negative XYZ flags, then
	 * shift Particles.Position by the delta. Per axis: both checked -> keep; positive only -> +|c|; negative only ->
	 * -|c|; neither -> 0. Keeps every particle at uniform density (unlike hemisphere/hemicircle restriction) and is
	 * exact for local-space emitters, since the shape vector is in simulation space aligned with the emitter's axes.
	 * Shared by the sphere and cylinder location converters. Call after the ShapeLocation module is configured.
	 */
	void ApplyAxisRestrictionFold(UCascadeConvEmitterContext* Emitter, bool PX, bool NX, bool PY, bool NY, bool PZ, bool NZ);
}
