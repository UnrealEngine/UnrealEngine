// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Math/Vector.h"
#include "Templates/TypeHash.h"
#include "VerseRuntimeType.h"
#include "Temporary.SpatialMath.vector3.gen.h"
#include "EpicGamesTemporary.SpatialMath.gen.h"

namespace verse {
	struct vector3
	{
		VECTOR3_BODY()
		double X = 0.0;
		double Y = 0.0;
		double Z = 0.0;

		EPICGAMESTEMPORARY_API bool operator==(const vector3& Other) const;
		friend EPICGAMESTEMPORARY_API uint32 GetTypeHash(const vector3& V);
	};

	namespace SpatialMath
	{
		// Native only utility API
		EPICGAMESTEMPORARY_API vector3 FromFVector(const FVector& v);
		EPICGAMESTEMPORARY_API FVector ToFVector(const vector3& v);
		EPICGAMESTEMPORARY_API vector3 FromDVector(const UE::Math::TVector<double>& v);
		EPICGAMESTEMPORARY_API UE::Math::TVector<double> ToDVector(const vector3& v);
		EPICGAMESTEMPORARY_API vector3 CreateVector3(double inX, double inY, double inZ);
	}

}
