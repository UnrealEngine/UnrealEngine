// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnimGenOfflineOverlayDrawing.h"
#include "Templates/SharedPointer.h"

#define UE_API ANIMGENOFFLINE_API

struct FDebugDrawer;
class ISequencer;
class UAnimGenOfflineGeneratorSection;
struct FAnimGenOfflineFootContactDebugData;

namespace UE::AnimGenOffline
{
	// Appearance of the foot contact markers drawn by DrawFootContactDebugData.
	struct FFootContactDrawParams
	{
		float CircleRadiusCm = 10.0f;

		// Height above the world ground plane the markers draw at, ignoring the joint's own height.
		float CircleLiftZCm = GroundOverlayLiftZCm;

		int32 NumCircleSegments = 20;

		// For paired feet (ball plus toe), true draws an oriented foot outline and false draws a circle
		// enclosing both joints. Unpaired points always draw a single circle.
		bool bDrawFootShape = true;
	};

	// Reusable scratch buffer for DrawFootContactDebugData. Keep one of these on the persistent caller
	// and pass it in so the per frame draw reuses the allocation instead of reallocating every frame.
	struct FFootContactDrawScratch
	{
		// One flag per contact point, marking points a foot pair already drew.
		TArray<bool> PointDrawnByPair;
	};

	// Draw a marker at each planted foot contact. Paired ball plus toe points draw an oriented foot
	// (or enclosing circle), unpaired points a single circle. Playhead contacts draw brighter (pass
	// null Sequencer to skip). Colors by foot: left red, right green.
	UE_API void DrawFootContactDebugData(const FDebugDrawer& Drawer,
	                                     const FAnimGenOfflineFootContactDebugData& FootContactData,
	                                     const UAnimGenOfflineGeneratorSection& Section,
	                                     const TSharedPtr<ISequencer>& Sequencer,
	                                     FFootContactDrawScratch& Scratch,
	                                     const FFootContactDrawParams& Params = FFootContactDrawParams());
}

#undef UE_API
