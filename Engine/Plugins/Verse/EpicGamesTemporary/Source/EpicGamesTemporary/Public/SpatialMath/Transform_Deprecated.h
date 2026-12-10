// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Vector3_Deprecated.h"
#include "Rotation_Deprecated.h"

#include "EpicGamesTemporary.SpatialMath.gen.h"
#include "Temporary.SpatialMath.transform.gen.h"

namespace verse {
struct transform
{
	TRANSFORM_BODY()
	vector3 Scale{ 1.0, 1.0, 1.0 };
	rotation Rotation;
	vector3 Translation;
};

namespace SpatialMath
{
	// Native only API
	EPICGAMESTEMPORARY_API FTransform GetFTransform(const transform& InTransform);
	EPICGAMESTEMPORARY_API transform IdentityTransform();
	EPICGAMESTEMPORARY_API transform CreateFromFTransform(const FTransform& Transform);
}

}
