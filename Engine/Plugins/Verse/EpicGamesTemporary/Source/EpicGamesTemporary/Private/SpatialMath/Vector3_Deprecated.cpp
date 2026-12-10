// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SpatialMath/Vector3_Deprecated.h"
#include "Math/PreciseFP.h"

#include "Temporary.SpatialMath.vector3.gen.ipp"

namespace verse
{

namespace SpatialMath
{

vector3 CreateVector3(double x, double y, double z)
{
	vector3 NewVector;

	NewVector.X = x;
	NewVector.Y = y;
	NewVector.Z = z;

	return NewVector;
}

vector3 FromFVector(const FVector& v)
{
	return CreateVector3(v.X, v.Y, v.Z);
}

FVector ToFVector(const vector3& v)
{
	return FVector(v.X, v.Y, v.Z);
}

vector3 FromDVector(const UE::Math::TVector<double>& v)
{
	return CreateVector3(v.X, v.Y, v.Z);
}

UE::Math::TVector<double> ToDVector(const vector3& v)
{
	return UE::Math::TVector<double>(v.X, v.Y, v.Z);
}

} // namespace Math

bool vector3::operator==(const vector3& Other) const
{
	return UE::PreciseFPEqual(X, Other.X)
		&& UE::PreciseFPEqual(Y, Other.Y)
		&& UE::PreciseFPEqual(Z, Other.Z);
}

uint32 GetTypeHash(const vector3& V)
{
	uint32 Hash = UE::PreciseFPHash(V.X);
	Hash = HashCombine(Hash, UE::PreciseFPHash(V.Y));
	Hash = HashCombine(Hash, UE::PreciseFPHash(V.Z));
	return Hash;
}

} // namespace verse
