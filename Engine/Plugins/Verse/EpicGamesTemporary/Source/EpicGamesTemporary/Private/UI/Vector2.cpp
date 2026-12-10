// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UI/Vector2.h"
#include "Math/PreciseFP.h"
#include "Temporary.UI.vector2.gen.ipp"

namespace verse
{

namespace SpatialMath
{ 
vector2 CreateVector2(double x, double y)
{
	vector2 NewVector2;

	NewVector2.X = x;
	NewVector2.Y = y;

	return NewVector2;
}

vector2 ToVector2(const FVector2D& v)
{
	return CreateVector2(v.X, v.Y);
}

FVector2D ToFVector2D(const vector2& v)
{
	return FVector2D(v.X, v.Y);
}

UE::Math::TVector2<double> ToDVector(const vector2& v)
{
	return UE::Math::TVector2<double>(v.X, v.Y);
}

} // SpatialMath

bool vector2::operator==(const vector2& Other) const
{
	return UE::PreciseFPEqual(X, Other.X) && UE::PreciseFPEqual(Y, Other.Y);
}

uint32 GetTypeHash(const vector2& V)
{
	return HashCombine(UE::PreciseFPHash(V.X), UE::PreciseFPHash(V.Y));
}

} // verse
