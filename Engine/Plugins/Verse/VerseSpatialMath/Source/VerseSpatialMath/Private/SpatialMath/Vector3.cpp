// Copyright Epic Games, Inc. All Rights Reserved.

#include "SpatialMath/Vector3.h"

#include "Math/PreciseFP.h"
#include "Math/UnitConversion.h"
#include "UObject/FortniteMainBranchObjectVersion.h"

#include "VerseSpatialMath.SpatialMath.gen.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Vector3)	

#if WITH_EDITOR

bool FVVector3::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	return false;
}

void FVVector3::PostSerialize(const FArchive& Ar)
{
	// Flip previously saved values, as Right was redirected to Left without any transformation
	if (Ar.IsLoading() && Ar.IsPersistent())
	{
		const int32 FNCurrentVersion = Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID);
		if (FNCurrentVersion < FFortniteMainBranchObjectVersion::VerseRightToLeftHandedness)
		{
			const FString& UnitValue = Ar.GetSerializedProperty()->GetMetaData( TEXT("Units"));
			TOptional<EUnit> PropertyUnits = !UnitValue.IsEmpty() ? FUnitConversion::UnitFromString(*UnitValue) : TOptional<EUnit>();
			if (!PropertyUnits.IsSet() || PropertyUnits.GetValue() != EUnit::Multiplier)
			{
				if (Left != 0.0)
				{
					Left *= -1.0;
				}
			}
		}
		if (FNCurrentVersion < FFortniteMainBranchObjectVersion::VerseRepairDataWithMinusZeroValue)
		{
			// This code will repair the fact that we introduced -0.0 in the data as -0.0 == 0.0
			if (Left == 0.0)
			{
				Left = 0.0;
			}
		}
	}
}

#endif // WITH_EDITOR

namespace VerseSpatialMath
{

FVVector3 CreateVector3(double InForward, double InLeft, double InUp)
{
	FVVector3 NewVector;

	NewVector.Forward = InForward;
	NewVector.Left = InLeft;
	NewVector.Up = InUp;

	return NewVector;
}

FVVector3 FromFVector(const FVector& V)
{
	// Note negating the Y as Y is considered Right in UE but we want Left in Verse
	// Only flipping the sign when the value is != 0 as we do not want to introduce unnecessary -0.0
	return CreateVector3(V.X, V.Y != 0.0 ? -V.Y : 0.0, V.Z);
}

FVVector3 FromScalarFVector(const FVector& V)
{
	// No flipping needed for Y as these are considered scalars
	return CreateVector3(V.X, V.Y, V.Z);
}

FVVector3 FromAxisFVector(const FVector& V)
{
	// Note UE uses a left hand rotation rule so axes of rotation need an additional sign change
	return FromFVector(-V);
}

FVector ToFVector(const FVVector3& V)
{
	// Note negating the Left as Y is considered Right in UE
	// Only flipping the sign when the value is != 0 as we do not want to introduce unnecessary -0.0
	return FVector(V.Forward, V.Left != 0.0 ? -V.Left : 0.0, V.Up);
}

FVector ToScalarFVector(const FVVector3& V)
{
	// No flipping needed for Y as these are considered scalars
	return FVector(V.Forward, V.Left, V.Up);
}

FVector ToAxisFVector(const FVVector3& V)
{
	// Note UE uses a left hand rotation rule so axes of rotation need an additional sign change
	return -ToFVector(V);
}

FVVector3 FromDVector(const UE::Math::TVector<double>& V)
{
	// Note negating the Left as Y is considered Right in UE
	// Only flipping the sign when the value is != 0 as we do not want to introduce unnecessary -0.0
	return CreateVector3(V.X, V.Y != 0.0 ? -V.Y : 0.0, V.Z);
}

FVVector3 FromScalarDVector(const UE::Math::TVector<double>& V)
{
	// No flipping needed for Y as these are considered scalars
	return CreateVector3(V.X, V.Y, V.Z);
}

FVVector3 FromAxisDVector(const UE::Math::TVector<double>& V)
{
	// Note UE uses a left hand rotation rule so axes of rotation need an additional sign change
	return FromDVector(-V);
}

UE::Math::TVector<double> ToDVector(const FVVector3& V)
{
	// Note negating the Left as Y is considered Right in UE
	// Only doing flipping the sign when the value is != 0 as we do not want to introduce unnecessary -0.0
	return UE::Math::TVector<double>(V.Forward, V.Left != 0.0 ? -V.Left : 0.0, V.Up);
}

UE::Math::TVector<double> ToScalarDVector(const FVVector3& V)
{
	// No flipping needed for y as these are considered scalars
	return UE::Math::TVector<double>(V.Forward, V.Left, V.Up);
}

UE::Math::TVector<double> ToAxisDVector(const FVVector3& V)
{
	// Note UE uses a left hand rotation rule so axes of rotation need an additional sign change
	return -ToDVector(V);
}

FString ToString(const FVVector3& V)
{
	return FString::Printf(TEXT("Forward=%3.3f Left=%3.3f Up=%3.3f"), V.Forward, V.Left, V.Up);
}

bool IsEqual(const FVVector3& A, const FVVector3& B, double Tolerance)
{
	return ToScalarFVector(A).Equals(ToScalarFVector(B), Tolerance);
}
	
} // VerseSpatialMath

bool FVVector3::operator==(const FVVector3& Other) const
{
	return UE::PreciseFPEqual(Forward, Other.Forward)
		&& UE::PreciseFPEqual(Left, Other.Left)
		&& UE::PreciseFPEqual(Up, Other.Up);
}

uint32 GetTypeHash(const FVVector3& V)
{
	uint32 Hash = UE::PreciseFPHash(V.Forward);
	Hash = HashCombine(Hash, UE::PreciseFPHash(V.Left));
	Hash = HashCombine(Hash, UE::PreciseFPHash(V.Up));
	return Hash;
}

