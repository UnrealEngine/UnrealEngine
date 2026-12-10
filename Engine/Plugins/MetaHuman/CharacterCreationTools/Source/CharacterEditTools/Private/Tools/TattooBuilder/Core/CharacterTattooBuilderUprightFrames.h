// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "Templates/PimplPtr.h"
#include "UObject/NameTypes.h"

struct FCharacterTattooBuilderSkinSnapshot;
struct FCharacterTattooBuilderSurfaceAnchor;

/**
 * stamp_orientation.UprightFrames on a skin snapshot: one history (previous anchor, point, recovering) across all surfaces.
 * POLE_SINE = sin 20°, MAX_STEP_CM = 5, RECOVERY = 45°/cm. Connected = same snapshot revision, distance <= 5 cm and
 * dot(nPrev, n) > .5; the carried right axis uses shortest-arc transport; at a pole the carried axis is kept (recovering); off the pole
 * the frame is upright and, while recovering or after crossing a pole, the turn is limited to 45°/cm x distance. An identical query
 * returns the cached frame. Frames are computed in reference (bind) space on the snapshot, never on posed positions.
 */
struct FCharacterTattooBuilderUprightFrames
{
	FCharacterTattooBuilderUprightFrames();
	~FCharacterTattooBuilderUprightFrames();

	/** Anchor at (surface, triangle, bary) with the upright/transport rule; bInContinue=false = single sample (no history). */
	bool Make(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, FName InSurface, int32 InTriangle, const FVector& InBarycentric,
		bool bInContinue, FCharacterTattooBuilderSurfaceAnchor& OutAnchor, FText& OutError);

	/** Clears the history (the next continued Make starts a new one). */
	void Reset();

	/** Resume from a saved anchor (handedness: up flipped when det differs). */
	void Seed(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, const FCharacterTattooBuilderSurfaceAnchor& InAnchor);

private:
	/** History state: previous anchor and point, snapshot revision, recovering flag, last query. */
	struct FImpl;
	TPimplPtr<FImpl> Impl;
};
