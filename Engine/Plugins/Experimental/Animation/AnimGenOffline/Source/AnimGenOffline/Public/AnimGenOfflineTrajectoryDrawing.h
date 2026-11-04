// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnimGenOfflineOverlayDrawing.h"

#define UE_API ANIMGENOFFLINE_API

struct FDebugDrawer;
class UAnimGenOfflineGeneratorSection;

namespace UE::AnimGenOffline
{
	// Appearance of the generated trajectory line drawn by DrawGeneratedTrajectory.
	struct FGeneratedTrajectoryDrawParams
	{
		// Height above each sampled position the line draws at.
		float LineLiftZCm = GroundOverlayLiftZCm;

		float LineThicknessCm = 0.0f;
	};

	// Draw the travel path of the last generation as a line through the frame data's cached world space
	// trajectory, colored per the editor settings. Only draws when the generated motion drives the actor.
	UE_API void DrawGeneratedTrajectory(const FDebugDrawer& Drawer,
	                                    const UAnimGenOfflineGeneratorSection& Section,
	                                    const FGeneratedTrajectoryDrawParams& Params = FGeneratedTrajectoryDrawParams());
}

#undef UE_API
