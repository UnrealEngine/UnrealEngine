// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Templates/TypeHash.h"
#include "Temporary.UI.vector2i.gen.h"

namespace verse {
	struct vector2i
	{
		VECTOR2I_BODY()
		int64 X;
		int64 Y;

		bool operator==(const vector2i& Other) const { return X == Other.X && Y == Other.Y; }
		friend uint32 GetTypeHash(const vector2i& V) { return HashCombine(GetTypeHash(V.X), GetTypeHash(V.Y)); }
	};

	namespace SpatialMath
	{
		// Native only utility API
		EPICGAMESTEMPORARY_API vector2i ToVector2i(const FVector2D& v);
		EPICGAMESTEMPORARY_API vector2i CreateVector2i(int64 inX, int64 inY);
	}
}
