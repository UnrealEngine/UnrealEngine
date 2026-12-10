// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Math/Vector2D.h"
#include "Templates/TypeHash.h"

#include "Temporary.UI.vector2.gen.h"

namespace verse {
	struct vector2
	{
		VECTOR2_BODY()
		double X;
		double Y;

		EPICGAMESTEMPORARY_API bool operator==(const vector2& Other) const;
		friend EPICGAMESTEMPORARY_API uint32 GetTypeHash(const vector2& V);
	};

	namespace SpatialMath
	{
		// Native only utility API
		EPICGAMESTEMPORARY_API vector2 CreateVector2(double inX, double inY);
		EPICGAMESTEMPORARY_API vector2 ToVector2(const FVector2D& v);
		EPICGAMESTEMPORARY_API FVector2D ToFVector2D(const vector2& v);
		EPICGAMESTEMPORARY_API UE::Math::TVector2<double> ToDVector(const vector2& v);
	}
}
