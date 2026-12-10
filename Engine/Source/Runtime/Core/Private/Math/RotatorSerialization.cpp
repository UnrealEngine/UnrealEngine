// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	RotatorSerialization.cpp: Out-of-line FArchive serializers for TRotator.

	These live in their own translation unit (rather than a low math-layer .cpp)
	because they pull Serialization/Archive.h and UObject/ObjectVersion.h, which
	sit above the math types in the Core submodule layering.  Keeping the
	serialization glue here lets Math/Rotator.h drop those higher-layer includes.

	The declarations in Rotator.h keep the CSameAs<FArchive> template signature so
	overload resolution (including the derived-archive delegating overload) is
	unchanged; only the bodies live here.
=============================================================================*/

#include "Math/Rotator.h"

#include "Serialization/Archive.h"
#include "UObject/ObjectVersion.h"

#include <type_traits>

namespace UE::Math
{

template <UE::CSameAs<FArchive> ArchiveType, typename T>
ArchiveType& operator<<(ArchiveType& Ar, TRotator<T>& R)
{
	if constexpr (std::is_same_v<T, double>)
	{
		if (Ar.UEVer() < EUnrealEngineObjectUE5Version::LARGE_WORLD_COORDINATES)
		{
			checkf(Ar.IsLoading(), TEXT("float -> double conversion applied outside of load!"));
			// Stored as floats, so serialize float and copy.
			float Pitch, Yaw, Roll;
			Ar << Pitch << Yaw << Roll;
			R = TRotator<double>(Pitch, Yaw, Roll);
			return Ar;
		}
	}

	Ar << R.Pitch << R.Yaw << R.Roll;
	return Ar;
}

} // namespace UE::Math

template CORE_API FArchive& UE::Math::operator<<(FArchive&, UE::Math::TRotator<float>&);
template CORE_API FArchive& UE::Math::operator<<(FArchive&, UE::Math::TRotator<double>&);
