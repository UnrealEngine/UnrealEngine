// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Vector.h"
#include "Templates/SubclassOf.h"

#include "NavMeshLinkInfo.generated.h"

class UNavArea;

/** Direction of a navmesh link between its Left and Right ends; the values of ENavLinkDirection, which Python cannot name. */
UENUM(meta = (PythonType))
enum class ENavMeshLinkDirection : uint8
{
	BothWays,
	LeftToRight,
	RightToLeft,
};

/**
 * One link baked into a navmesh: what the viewport draws of it, and its ends and direction as baked.
 * The engine's link processors bake an authored RightToLeft link with its Left and Right swapped.
 */
USTRUCT()
struct FNavMeshLinkInfo
{
	GENERATED_BODY()

	/** World-space end the arc is drawn from. With both ends connected: Left snapped to the navmesh, or Right for a RightToLeft link. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector Start = FVector::ZeroVector;

	/** World-space end the one-way arrowhead is drawn at. With both ends connected: Right snapped to the navmesh, or Left for a RightToLeft link. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector End = FVector::ZeroVector;

	/** World-space Left end as baked, before snapping to the navmesh. The viewport does not show it. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector Left = FVector::ZeroVector;

	/** World-space Right end as baked, before snapping to the navmesh. The viewport does not show it. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector Right = FVector::ZeroVector;

	/** Which way the link can be traversed between Left and Right. The viewport shows only whether it is BothWays (an arrowhead at each end). */
	UPROPERTY(meta = (PythonReadOnly))
	ENavMeshLinkDirection Direction = ENavMeshLinkDirection::BothWays;

	/** Nav area of the link, which gives the arc its colour and the link its cost; null when the area id has no registered class. */
	UPROPERTY(meta = (PythonReadOnly))
	TSubclassOf<UNavArea> AreaClass;

	/** True for a link the navmesh generated (RecastNavMesh Generate Nav Links); false for an authored one. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bGenerated = false;

	/** True for a generated link the tile generator disabled, as a modifier blocking it does; such a link is not traversable. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bDisabledByGenerator = false;

	/**
	 * True when both ends are connected to the navmesh. False when an end found no navmesh within its snap distance, when both ends
	 * landed on the same polygon, or while the far end's tile is not built; such a link is not traversable, is drawn only with
	 * Draw Failed and Valid NavLinks, and its Start and End do not tell where the unconnected end is. Left and Right still do.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bBothEndsConnected = false;
};
