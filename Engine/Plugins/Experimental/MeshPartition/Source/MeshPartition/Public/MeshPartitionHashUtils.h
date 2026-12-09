// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "CoreTypes.h"
#include "Hash/Blake3.h"
#include "Math/MathFwd.h"
#include "Templates/Requires.h"

#include <type_traits>

#define UE_API MESHPARTITION_API

namespace UE::MeshPartition
{
/**
 * IMPORTANT: this hashes padding bytes too, which are not guaranteed to be initialized and are therefore a
 * source of non-deterministic cache keys. 
 */
template <typename Type>
inline void AppendHashPODType(FBlake3& Hasher, const Type& InData)
{
	Hasher.Update(reinterpret_cast<const uint8*>(&InData), sizeof(Type));
}

/** Hash the characters of a string, excluding the null terminator and any allocation slack. */
inline void AppendHash(FBlake3& Hasher, FStringView InString)
{
	Hasher.Update(InString.GetData(), InString.Len() * sizeof(TCHAR));
}

/**
 * Hash a bounding box.
 *
 * Required because FBox is {FVector, FVector, uint8}, so 7 of its 56 bytes are trailing padding. Min and Max
 * are only hashed for a valid box; they hold indeterminate values otherwise.
 */
UE_API void AppendHash(FBlake3& Hasher, const FBox& InBox);

/**
 * Hash a 2D bounding box.
 *
 * Required for the same reason as the FBox overload: FBox2f is {FVector2f, FVector2f, bool}, so 3 of its 20
 * bytes are trailing padding.
 */
UE_API void AppendHash(FBlake3& Hasher, const FBox2f& InBox);
} // namespace UE::MeshPartition

#undef UE_API
