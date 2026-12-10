// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
#include "Math/Quat.h"
#include "Misc/Optional.h"
#include "SpatialMath/Vector3.h"
#include "Templates/TypeHash.h"

#include "Rotation.generated.h"

USTRUCT(BlueprintType, Verse = (Name = "rotation", Module = "SpatialMath", NoAlias, persona_constructible, predicts_native_value))
struct FVRotation
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Transform")
	FQuat Quaternion = FQuat::Identity;

#if WITH_EDITORONLY_DATA
	/**
	 * LUF Euler degrees exactly as the user entered them (Left, Up, Forward). Writers use VerseSpatialMath::SetAuthoredEuler, which derives Quaternion.
	 * Readers use VerseSpatialMath::GetDisplayEulerDegrees, which ignores these once they stop producing Quaternion.
	 * Editor-only because only editing surfaces preserve Euler intent; runtime code works with Quaternion alone.
	 */
	UPROPERTY(NotReplicated)
	TOptional<FVVector3> AuthoredEulerDegrees;

	/**
	 * Imports property by property, then reconciles AuthoredEulerDegrees with the imported Quaternion. Text export rounds Quaternion to 6 decimals, so when the
	 * Euler matches within that rounding, Quaternion is rebuilt from the Euler. Otherwise the Euler is dropped.
	 * Every text import path (paste, nested struct members, copy/paste of owning objects) reconciles here, so no caller needs its own fixup.
	 */
	VERSESPATIALMATH_API bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);
#endif // WITH_EDITORONLY_DATA

	VERSESPATIALMATH_API bool operator==(const FVRotation& Other) const;
	friend VERSESPATIALMATH_API uint32 GetTypeHash(const FVRotation& R);

	/**
	 * Allow serialization from a legacy verse::rotation to FVRotation. */
	VERSESPATIALMATH_API bool SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot);
};

template<>
struct TStructOpsTypeTraits<FVRotation> : public TStructOpsTypeTraitsBase2<FVRotation>
{
	enum
	{
		// Identity stays quaternion-only because Verse '=' goes through CompareScriptStruct
		WithIdenticalViaEquality = true,
#if WITH_EDITORONLY_DATA
		WithImportTextItem = true,
#endif // WITH_EDITORONLY_DATA
		WithStructuredSerializeFromMismatchedTag = true,
	};
};

// The VerseVM persists a rotation by reading and writing the FQuat at its start (see Verse::RotationToPersistentJson).
static_assert(STRUCT_OFFSET(FVRotation, Quaternion) == 0);

// Only used to do the custom SerializeFromMismatchedTag 
USTRUCT()
struct FVerseRotation_Deprecated_Copy
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Transform")
	FQuat Quaternion = FQuat::Identity;
};

namespace VerseSpatialMath
{
	// Native only API
	VERSESPATIALMATH_API FVVector3 MakeLUFEulerDegrees(double Left, double Up, double Forward);

	/**
	 * LUF Euler degrees for Quat. Matches FQuat::ToLUFEuler away from gimbal lock.
	 * At Up = +/-90 the Left and Forward inputs are only floating point noise, so Forward is pinned to 0 and Left gets the combined angle.
	 * Within about 1e-6 rad of Up = +/-90 the pinned Forward can miss Quat by more than the DoesLUFEulerMatchQuat tolerance.
	 */
	VERSESPATIALMATH_API FVVector3 ToStableLUFEulerDegrees(const FQuat& Quat);

	/**
	 * ToStableLUFEulerDegrees, or its (L + 180, 180 - U, F + 180) twin when the twin has the smaller |Left| + |Forward|.
	 * A rotation with Up beyond 90 then shows as (0, 120, 0) rather than (180, 60, 180). Ties, including every gimbal lock triple, keep ToStableLUFEulerDegrees.
	 * Where |Left| + |Forward| is close to 180 for both, a tiny change to Quat can switch which triple comes back.
	 */
	VERSESPATIALMATH_API FVVector3 ToPreferredLUFEulerDegrees(const FQuat& Quat);

	/** True when A and B are equal or opposite within Tolerance per component, since Q and -Q are the same rotation. */
	VERSESPATIALMATH_API bool IsSameRotation(const FQuat& A, const FQuat& B, double Tolerance);

#if WITH_EDITORONLY_DATA
	/** The Euler every editor surface shows: authored Euler while valid, otherwise ToPreferredLUFEulerDegrees(Quaternion). */
	VERSESPATIALMATH_API FVVector3 GetDisplayEulerDegrees(const FVRotation& Rotation);

	/** Sets AuthoredEulerDegrees and derives Quaternion from it. */
	VERSESPATIALMATH_API void SetAuthoredEuler(FVRotation& Rotation, const FVVector3& EulerDegrees);

	/**
	 * Sets AuthoredEulerDegrees to the LUF Euler triple closest to ReferenceDegrees that reproduces Quaternion, so gizmo drags keep winding.
	 * Considers both (L, U, F) and (L + 180, 180 - U, F + 180) and every 360 degree winding of each axis. At gimbal lock it holds the reference's Forward
	 * and puts the change in Left, rather than the closest Left/Forward split, so a typed Forward never drifts.
	 * Resets AuthoredEulerDegrees when no triple reproduces Quaternion, which can happen near Up = +/-90. Quaternion is never rewritten.
	 */
	VERSESPATIALMATH_API void SetAuthoredEulerClosestTo(FVRotation& Rotation, const FVVector3& ReferenceDegrees);
#endif // WITH_EDITORONLY_DATA
}
