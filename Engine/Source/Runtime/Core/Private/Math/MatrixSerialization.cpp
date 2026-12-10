// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MatrixSerialization.cpp: Out-of-line FArchive serializers for TMatrix.

	These live in their own translation unit (rather than a low math-layer .cpp)
	because they pull Serialization/Archive.h and UObject/ObjectVersion.h, which
	sit above the math types in the Core submodule layering.  Keeping the
	serialization glue here lets Math/Matrix.h drop those higher-layer includes.

	The declarations in Matrix.h keep the CSameAs<FArchive> template signature so
	overload resolution (including the derived-archive delegating overload) is
	unchanged; only the bodies live here.
=============================================================================*/

#include "Math/Matrix.h"
#include "Serialization/Archive.h"
#include "UObject/ObjectVersion.h"

#include <type_traits>

namespace UE::Math
{

template <UE::CSameAs<FArchive> ArchiveType, typename T>
ArchiveType& operator<<(ArchiveType& Ar, TMatrix<T>& M)
{
	if constexpr (std::is_same_v<T, double>)
	{
		if (Ar.UEVer() < EUnrealEngineObjectUE5Version::LARGE_WORLD_COORDINATES)
		{
			checkf(Ar.IsLoading(), TEXT("float -> double conversion applied outside of load!"));
			// Stored as floats, so serialize float and copy.
			for (int32 Row = 0; Row < 4; ++Row)
			{
				float Col0, Col1, Col2, Col3;
				Ar << Col0 << Col1 << Col2 << Col3;
				M.M[Row][0] = Col0;
				M.M[Row][1] = Col1;
				M.M[Row][2] = Col2;
				M.M[Row][3] = Col3;
			}

			M.DiagnosticCheckNaN();
			return Ar;
		}
	}

	Ar << M.M[0][0] << M.M[0][1] << M.M[0][2] << M.M[0][3];
	Ar << M.M[1][0] << M.M[1][1] << M.M[1][2] << M.M[1][3];
	Ar << M.M[2][0] << M.M[2][1] << M.M[2][2] << M.M[2][3];
	Ar << M.M[3][0] << M.M[3][1] << M.M[3][2] << M.M[3][3];

	M.DiagnosticCheckNaN();
	return Ar;
}

} // namespace UE::Math

template CORE_API FArchive& UE::Math::operator<<(FArchive&, UE::Math::TMatrix<float>&);
template CORE_API FArchive& UE::Math::operator<<(FArchive&, UE::Math::TMatrix<double>&);
