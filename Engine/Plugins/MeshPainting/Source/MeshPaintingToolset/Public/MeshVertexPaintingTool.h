// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Engine/HitResult.h"
#include "MeshPaintingToolsetTypes.h"
#include "MeshPaintToolTypes.h"

PRAGMA_DISABLE_DEPRECATION_WARNINGS
struct UE_DEPRECATED(6.0, "Only the removed legacy mesh paint tools used this.") FPaintRayResults
{
	FMeshPaintParameters Params;
	FHitResult BestTraceResult;
};
PRAGMA_ENABLE_DEPRECATION_WARNINGS
