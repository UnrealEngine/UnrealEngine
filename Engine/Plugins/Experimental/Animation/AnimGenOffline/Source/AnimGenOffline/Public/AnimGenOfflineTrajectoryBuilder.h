// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/FrameRate.h"

#define UE_API ANIMGENOFFLINE_API

class ISequencer;
class UAnimGenOfflineGeneratorSection;

namespace UE::AnimGenOffline
{
	struct FAnimGenOfflineCoordinatePolicy;

	// Samples world transforms and converts model buffers using Policy. Returns false when sampling fails.
	// bRelativeToInitialPosition offsets only model positions from OutInitialTransform, the first world sample.
	UE_API bool BuildTrajectoryBuffers(ISequencer& Sequencer, const UAnimGenOfflineGeneratorSection& Section,
	                                   FFrameRate TargetFrameRate, const FAnimGenOfflineCoordinatePolicy& Policy,
	                                   TArray<FTransform>& OutRootTransforms, FTransform& OutInitialTransform,
	                                   TArray<float>& OutPositions, TArray<float>& OutOrientations, bool bRelativeToInitialPosition = false);
}

#undef UE_API
