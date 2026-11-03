// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/TypeHash.h"

namespace UE::ProvenanceC2PA
{
/** Indexes FManifestHistory::Ingredients. */
struct FIngredientIndexC2PA
{
	int32 Value = INDEX_NONE;

	bool IsValid() const { return Value != INDEX_NONE; }

	friend bool operator==(FIngredientIndexC2PA, FIngredientIndexC2PA) = default;
	friend uint32 GetTypeHash(FIngredientIndexC2PA InIndex) { return GetTypeHash(InIndex.Value); }
};
}
