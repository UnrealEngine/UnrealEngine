// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "UObject/NameTypes.h"

class UCharacterTattooBuilderSurfaceData;
struct FCharacterTattooBuilderSkinSnapshot;
struct FCharacterTattooBuilderSurfaceAnchor;

/** Stamp anchors: make from a surface point or a UV, and resolve against the current snapshot. */
namespace UE::CharacterEditTools::Tattoo::Anchors
{
	/** Surface.anchor_at + the upright rule (stamp_orientation single sample, no history; handedness -1). */
	bool MakeFromSurfacePoint(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, FName InSurface, int32 InTriangle, const FVector& InBarycentric,
		FCharacterTattooBuilderSurfaceAnchor& OutAnchor, FText& OutError);

	/** Native surface: UV0 -> triangle (UV BVH, unique containing triangle). Transfer surface: authoring UV -> transfer triangle -> target UV0 -> triangle. */
	bool MakeFromUV(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, const UCharacterTattooBuilderSurfaceData* InTransferData, FName InSurface,
		const FVector2D& InUV, FCharacterTattooBuilderSurfaceAnchor& OutAnchor, FText& OutError);

	/** Valid when the surface exists, SurfaceRevision == Data->TopologyRevision, triangle in range, barycentric/frame valid (prototype Anchor.validate tolerances). */
	bool Resolve(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, const FCharacterTattooBuilderSurfaceAnchor& InAnchor, FText& OutError);
}
