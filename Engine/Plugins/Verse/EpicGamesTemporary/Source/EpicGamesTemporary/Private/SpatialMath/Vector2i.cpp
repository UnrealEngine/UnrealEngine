// Copyright Epic Games, Inc. All Rights Reserved.

#include "SpatialMath/Vector2i.h"
#include "Temporary.SpatialMath.vector2i.gen.ipp"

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
