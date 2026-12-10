// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "SpatialMath/Transform.h"

#include "SpatialMath/Rotation.h"
#include "SpatialMath/RotationInternal.h"
#include "SpatialMath/Vector3.h"


#include UE_INLINE_GENERATED_CPP_BY_NAME(Transform)

namespace VerseSpatialMath
{

FTransform GetFTransform(const FVTransform& InTransform)
{
	FTransform Transform(InTransform.Rotation.Quaternion, ToFVector(InTransform.Translation), ToScalarFVector(InTransform.Scale));
	return Transform;
}

FVTransform IdentityTransform()
{
	return CreateFromFTransform(FTransform::Identity);
}

FVTransform CreateFromFTransform(const FTransform& Transform)
{
	FVTransform NewObj;

	NewObj.Translation = FromFVector(Transform.GetTranslation());
	NewObj.Rotation.Quaternion = Transform.GetRotation();
	NewObj.Scale = FromScalarFVector(Transform.GetScale3D());

	return NewObj;
}

FVTransform CreateFromFTransformKeepingAuthoredEuler(const FTransform& Transform, const FVTransform& Previous)
{
	FVTransform Result = CreateFromFTransform(Transform);
#if WITH_EDITORONLY_DATA
	Result.Rotation.AuthoredEulerDegrees = Previous.Rotation.AuthoredEulerDegrees;
	ClearAuthoredEulerIfStale(Result.Rotation);
#endif
	return Result;
}

FVTransform CreateFromFTransformAligningAuthoredEuler(const FTransform& Transform, const FVTransform& Previous)
{
	FVTransform Result = CreateFromFTransformKeepingAuthoredEuler(Transform, Previous);
#if WITH_EDITORONLY_DATA
	if (Result.Rotation.AuthoredEulerDegrees.IsSet())
	{
		return Result;
	}
	// Setter noise can push a still-valid Euler past the match tolerance, so realign it even when the rotation is unchanged
	const bool bRotationChanged = !IsSameRotation(Result.Rotation.Quaternion.GetNormalized(), Previous.Rotation.Quaternion.GetNormalized(), 1e-9);
	if (bRotationChanged || HasValidAuthoredEuler(Previous.Rotation))
	{
		SetAuthoredEulerClosestTo(Result.Rotation, GetDisplayEulerDegrees(Previous.Rotation));
	}
#endif
	return Result;
}

} // VerseSpatialMath

bool FVTransform::operator==(const FVTransform& Other) const
{
	return Translation == Other.Translation
		&& Rotation == Other.Rotation
		&& Scale == Other.Scale;
}

uint32 GetTypeHash(const FVTransform& T)
{
	uint32 Hash = GetTypeHash(T.Translation);
	Hash = HashCombine(Hash, GetTypeHash(T.Rotation));
	Hash = HashCombine(Hash, GetTypeHash(T.Scale));
	return Hash;
}
