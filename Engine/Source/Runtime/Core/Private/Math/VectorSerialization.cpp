// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	VectorSerialization.cpp: Out-of-line archive serializers for the core math
	vector types.

	These live in their own translation unit (rather than UnrealMath.cpp) because
	they pull Serialization/Archive.h, Serialization/StructuredArchive.h and
	UObject/ObjectVersion.h, which sit above the math types in the Core submodule
	layering.  UnrealMath.cpp is intended to stay at the low (math) layer; keeping
	the serialization glue here avoids dragging those higher-layer includes down
	with it.

	The declarations in Vector.h / Vector2D.h / Vector4.h deliberately keep the
	concrete, scalar-templated FArchive& signature so overload resolution against
	Chaos's derived-vector serializers is unchanged; only the bodies live here.
=============================================================================*/

#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "Serialization/Archive.h"
#include "Serialization/StructuredArchive.h"
#include "UObject/ObjectVersion.h"

namespace UE::Math
{

template <typename T>
FArchive& operator<<(FArchive& Ar, TVector<T>& V)
{
	if constexpr (std::is_same_v<T, double>)
	{
		if (Ar.UEVer() < EUnrealEngineObjectUE5Version::LARGE_WORLD_COORDINATES)
		{
			checkf(Ar.IsLoading(), TEXT("float -> double conversion applied outside of load!"));
			// Stored as floats, so serialize float and copy.
			float X, Y, Z;

			Ar << X;
			Ar << Y;
			Ar << Z;

			V = TVector<double>(X, Y, Z);

			V.DiagnosticCheckNaN();
			return Ar;
		}
	}

	// @warning BulkSerialize: FVector3f is serialized as memory dump
	// See TArray::BulkSerialize for detailed description of implied limitations.
	Ar << V.X << V.Y << V.Z;

	V.DiagnosticCheckNaN();
	return Ar;
}

template <typename T>
FArchive& operator<<(FArchive& Ar, TVector2<T>& V)
{
	if constexpr (std::is_same_v<T, double>)
	{
		if (Ar.UEVer() < EUnrealEngineObjectUE5Version::LARGE_WORLD_COORDINATES)
		{
			checkf(Ar.IsLoading(), TEXT("float -> double conversion applied outside of load!"));
			// Stored as floats, so serialize float and copy.
			float X, Y;
			Ar << X << Y;
			V = TVector2<double>(X, Y);

			return Ar;
		}
	}

	// @warning BulkSerialize: TVector2<T> is serialized as memory dump
	// See TArray::BulkSerialize for detailed description of implied limitations.
	Ar << V.X << V.Y;

	return Ar;
}

template <typename T>
FArchive& operator<<(FArchive& Ar, TVector4<T>& V)
{
	if constexpr (std::is_same_v<T, double>)
	{
		if (Ar.UEVer() < EUnrealEngineObjectUE5Version::LARGE_WORLD_COORDINATES)
		{
			checkf(Ar.IsLoading(), TEXT("float -> double conversion applied outside of load!"));
			// Stored as floats, so serialize float and copy.
			float X, Y, Z, W;
			Ar << X << Y << Z << W;
			V = TVector4<double>(X, Y, Z, W);

			return Ar;
		}
	}

	Ar << V.X << V.Y << V.Z << V.W;

	return Ar;
}

template <typename T>
void operator<<(FStructuredArchiveSlot Slot, TVector<T>& V)
{
	FStructuredArchiveRecord Record = Slot.EnterRecord();

	if constexpr (std::is_same_v<T, double>)
	{
		if (Slot.GetUnderlyingArchive().UEVer() < EUnrealEngineObjectUE5Version::LARGE_WORLD_COORDINATES)
		{
			checkf(Slot.GetUnderlyingArchive().IsLoading(), TEXT("float -> double conversion applied outside of load!"));
			// Stored as floats, so serialize float and copy.
			float X, Y, Z;
			Record << SA_VALUE(TEXT("X"), X);
			Record << SA_VALUE(TEXT("Y"), Y);
			Record << SA_VALUE(TEXT("Z"), Z);

			V = TVector<double>(X, Y, Z);

			V.DiagnosticCheckNaN();
			return;
		}
	}

	// @warning BulkSerialize: FVector3f is serialized as memory dump
	// See TArray::BulkSerialize for detailed description of implied limitations.
	Record << SA_VALUE(TEXT("X"), V.X);
	Record << SA_VALUE(TEXT("Y"), V.Y);
	Record << SA_VALUE(TEXT("Z"), V.Z);

	V.DiagnosticCheckNaN();
}

template <typename T>
void operator<<(FStructuredArchiveSlot Slot, TVector2<T>& V)
{
	FStructuredArchiveStream Stream = Slot.EnterStream();

	if constexpr (std::is_same_v<T, double>)
	{
		if (Slot.GetUnderlyingArchive().UEVer() < EUnrealEngineObjectUE5Version::LARGE_WORLD_COORDINATES)
		{
			checkf(Slot.GetUnderlyingArchive().IsLoading(), TEXT("float -> double conversion applied outside of load!"));
			// Stored as floats, so serialize float and copy.
			float X, Y;
			Stream.EnterElement() << X;
			Stream.EnterElement() << Y;
			V = TVector2<double>(X, Y);

			return;
		}
	}

	// @warning BulkSerialize: TVector2<T> is serialized as memory dump
	// See TArray::BulkSerialize for detailed description of implied limitations.
	Stream.EnterElement() << V.X;
	Stream.EnterElement() << V.Y;
}

} // namespace UE::Math

template CORE_API FArchive& UE::Math::operator<<(FArchive&, UE::Math::TVector<float>&);
template CORE_API FArchive& UE::Math::operator<<(FArchive&, UE::Math::TVector<double>&);
template CORE_API FArchive& UE::Math::operator<<(FArchive&, UE::Math::TVector2<float>&);
template CORE_API FArchive& UE::Math::operator<<(FArchive&, UE::Math::TVector2<double>&);
template CORE_API FArchive& UE::Math::operator<<(FArchive&, UE::Math::TVector4<float>&);
template CORE_API FArchive& UE::Math::operator<<(FArchive&, UE::Math::TVector4<double>&);

template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TVector<float>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TVector<double>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TVector2<float>&);
template CORE_API void UE::Math::operator<<(FStructuredArchiveSlot, UE::Math::TVector2<double>&);
