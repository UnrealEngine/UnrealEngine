// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"
#include "CoreTypes.h"
#include "Hash/Blake3.h"
#include "Math/MathFwd.h"
#include "Templates/Requires.h"

#include <type_traits>

#define UE_API MESHPARTITIONEDITOR_API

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
} // namespace UE::MeshPartition

#undef UE_API
