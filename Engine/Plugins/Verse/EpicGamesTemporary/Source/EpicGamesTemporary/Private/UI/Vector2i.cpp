// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UI/Vector2i.h"
#include "Temporary.UI.vector2i.gen.ipp"

namespace verse 
{

namespace SpatialMath
{

vector2i CreateVector2i(int64 x, int64 y)
{
	vector2i NewVector2;

	NewVector2.X = x;
	NewVector2.Y = y;

	return NewVector2;
}

vector2i ToVector2i(const FVector2D& v)
{
	return CreateVector2i(v.X, v.Y);
}

} // SpatialMath

} // verse 
