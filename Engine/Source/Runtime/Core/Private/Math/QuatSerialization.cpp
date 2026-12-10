// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	QuatSerialization.cpp: Out-of-line FArchive serializers for TQuat.

	These live in their own translation unit (rather than a low math-layer .cpp)
	because they pull Serialization/Archive.h and UObject/ObjectVersion.h, which
	sit above the math types in the Core submodule layering.  Keeping the
	serialization glue here lets Math/Quat.h drop those higher-layer includes.

	The declarations in Quat.h keep the CSameAs<FArchive> template signature so
	overload resolution (including the derived-archive delegating overload) is
	unchanged; only the bodies live here.
=============================================================================*/

#include "Math/Quat.h"

#include "Serialization/Archive.h"
#include "UObject/ObjectVersion.h"

#include <type_traits>

namespace UE::Math
{

template <UE::CSameAs<FArchive> ArchiveType, typename T>
ArchiveType& operator<<(ArchiveType& Ar, TQuat<T>& F)
{
	if constexpr (std::is_same_v<T, double>)
	{
		if (Ar.UEVer() < EUnrealEngineObjectUE5Version::LARGE_WORLD_COORDINATES)
		{
			checkf(Ar.IsLoading(), TEXT("float -> double conversion applied outside of load!"));
			// Stored as floats, so serialize float and copy.
			float X, Y, Z, W;
			Ar << X << Y << Z << W;
			if (Ar.IsLoading())
			{
				F = TQuat<double>(X, Y, Z, W);
			}

			return Ar;
		}
	}

	return Ar << F.X << F.Y << F.Z << F.W;
}

} // namespace UE::Math

template CORE_API FArchive& UE::Math::operator<<(FArchive&, UE::Math::TQuat<float>&);
template CORE_API FArchive& UE::Math::operator<<(FArchive&, UE::Math::TQuat<double>&);
