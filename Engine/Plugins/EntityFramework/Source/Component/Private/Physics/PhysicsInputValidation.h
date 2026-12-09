// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SpatialMath/Vector3.h"

class UObject;

/**
 * Rejection of calls to the mesh part physics API (has_dynamics, has_collision and has_ue_physics_properties).
 * A function rejects a call for one of two reasons:
 *  - An input value is invalid, for example NaN or Inf.
 *  - The state of the physics bodies does not allow the call, even though the input values are valid. For example,
 *    the combined inertia of the bodies of a mesh part is too close to singular to invert accurately.
 * A function that rejects a call reports it with ReportRejectedInput and makes no change.
 * The report is a warning in LogPhysics.
 */
namespace verse::PhysicsInputValidation
{
	/**
	 * Reports that a physics function rejected a call, because of an invalid input value or because of the state of
	 * the physics bodies.
	 * @param Owner         The object that received the call. Used to identify the object in the message.
	 * @param FunctionName  The Verse name of the function, for example "SetLinearVelocity".
	 * @param Reason        Describes the rejected value, or the state of the bodies that caused the rejection.
	 */
	void ReportRejectedInput(const UObject* Owner, const TCHAR* FunctionName, const FString& Reason);

	/**
	 * Returns true if Value is finite. Otherwise reports the rejected input and returns false.
	 * @param ParameterName  The Verse name of the parameter, for example "LinearVelocity".
	 */
	bool ValidateFinite(const UObject* Owner, const TCHAR* FunctionName, const TCHAR* ParameterName, double Value);

	/**
	 * Returns true if all components of Value are finite. Otherwise reports the rejected input and returns false.
	 * @param ParameterName  The Verse name of the parameter, for example "LinearVelocity".
	 */
	bool ValidateFinite(
		const UObject* Owner, const TCHAR* FunctionName, const TCHAR* ParameterName, const FVVector3& Value);

	/**
	 * Returns true if all components of Value are finite. Otherwise reports a rejected call and returns false.
	 * Use this for a value that is calculated from valid input, before it is passed to the physics engine. The
	 * calculation (for example a unit conversion) can make a value that is too large to represent. Use ValidateFinite
	 * for the input values themselves.
	 * The report does not include Value, because Value is in engine units and the caller passed values in Verse units.
	 */
	bool ValidateCalculatedFinite(const UObject* Owner, const TCHAR* FunctionName, const FVector& Value);
}
