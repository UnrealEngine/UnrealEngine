// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SpatialMath/Transform_Deprecated.h"

#include "SpatialMath/Vector3_Deprecated.h"
#include "SpatialMath/Rotation_Deprecated.h"

#include "Temporary.SpatialMath.transform.gen.ipp"

namespace verse 
{

namespace SpatialMath
{

FTransform GetFTransform(const transform& InTransform)
{
	FTransform Transform(InTransform.Rotation.Quaternion, ToFVector(InTransform.Translation), ToFVector(InTransform.Scale));
	return Transform;
}

transform IdentityTransform()
{
	return verse::SpatialMath::CreateFromFTransform(FTransform::Identity);
}

transform CreateFromFTransform(const FTransform& Transform)
{
	transform NewObj;

	NewObj.Translation = FromFVector(Transform.GetTranslation());
	NewObj.Rotation.Quaternion = Transform.GetRotation();
	NewObj.Scale = FromFVector(Transform.GetScale3D());

	return NewObj;
}

} // SpatialMath

} // verse
