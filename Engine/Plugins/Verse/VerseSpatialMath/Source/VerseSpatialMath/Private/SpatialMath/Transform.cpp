// Copyright Epic Games, Inc. All Rights Reserved.
#include "SpatialMath/Transform.h"

#include "SpatialMath/Rotation.h"
#include "SpatialMath/Vector3.h"

#include "VerseSpatialMath.SpatialMath.gen.h"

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
