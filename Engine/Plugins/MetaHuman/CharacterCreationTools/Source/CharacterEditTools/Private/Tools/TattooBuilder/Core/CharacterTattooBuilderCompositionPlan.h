// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Misc/Guid.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

struct FCharacterTattooBuilderSkinSnapshot;
struct FCharacterTattooBuilderState;

/** Per surface, the ordered contributions of the working state (skin_routing.CompositionPlan) and its dirty key. */
struct FCharacterTattooBuilderSurfacePlan
{
	FName Surface;
	/** Stack indices of contributing UV layers on this surface and stamps that touch it, bottom to top. */
	TArray<int32> LayerIndices;
	/**
	 * 64-bit hash of per-contribution pixel keys (excludes name/aspect lock; skin_routing._pixels), resolution, gutter, data revisions,
	 * artwork identity. 64-bit because an equal key skips the surface's composite (a collision would leave stale pixels).
	 */
	uint64 DirtyKey = 0;
};

namespace UE::CharacterEditTools::Tattoo
{
	/**
	 * Builds one plan per snapshot surface (or per UV surface of InState without a snapshot). InStampTouchesSurface(LayerId, SurfaceIndex)
	 * tells whether a stamp's projection reaches a snapshot surface. A surface whose DirtyKey equals the last submitted key is skipped by the tool.
	 */
	void BuildCompositionPlan(const FCharacterTattooBuilderState& InState, const FCharacterTattooBuilderSkinSnapshot* InSnapshot,
		TFunctionRef<bool(const FGuid&, int32 /*Surface*/)> InStampTouchesSurface, TArray<FCharacterTattooBuilderSurfacePlan>& OutPlans);
}
