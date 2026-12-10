// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	PlaneSerialization.cpp: Out-of-line FArchive serializers for TPlane.

	These live in their own translation unit (rather than a low math-layer .cpp)
	because they pull Serialization/Archive.h and UObject/ObjectVersion.h, which
	sit above the math types in the Core submodule layering.  Keeping the
	serialization glue here lets Math/Plane.h drop those higher-layer includes.

	The declarations in Plane.h keep the CSameAs<FArchive> template signature so
	overload resolution (including the derived-archive delegating overload) is
	unchanged; only the bodies live here.
=============================================================================*/

#include "Math/Plane.h"

#include "Serialization/Archive.h"
#include "UObject/ObjectVersion.h"

#include <type_traits>

namespace UE::Math
{

template <UE::CSameAs<FArchive> ArchiveType, typename T>
ArchiveType& operator<<(ArchiveType& Ar, TPlane<T>& P)
{
	Ar << (TVector<T>&)P;

	if constexpr (std::is_same_v<T, double>)
	{
		if (Ar.UEVer() < EUnrealEngineObjectUE5Version::LARGE_WORLD_COORDINATES)
		{
			checkf(Ar.IsLoading(), TEXT("float -> double conversion applied outside of load!"));
			// Stored as floats, so serialize float and copy.
			float SW;
			Ar << SW;
			P.W = SW;

			P.DiagnosticCheckNaN();
			return Ar;
		}
	}

	Ar << P.W;

	P.DiagnosticCheckNaN();
	return Ar;
}

} // namespace UE::Math

template CORE_API FArchive& UE::Math::operator<<(FArchive&, UE::Math::TPlane<float>&);
template CORE_API FArchive& UE::Math::operator<<(FArchive&, UE::Math::TPlane<double>&);
