// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UAnimSequence;
class USkinnedAsset;

struct FAnimSequenceBoundsSweepSettings
{
	/** Samples per second. Zero or less samples every native frame. */
	float TargetSampleRate = 0.0f;

	/** If non-zero, sample native frames at this stride instead of using TargetSampleRate. */
	int32 SampleFrameStep = 0;

};

/**
 * Sweeps a sequence against the mesh physics asset bounds bodies and returns the union of the
 * body bounds over the sampled poses, seeded with the mesh reference bounds. Only the bounds
 * bodies and their ancestors are decompressed and evaluated. Meshes without a physics asset fall
 * back to sweeping every bone position.
 */
ENGINE_API bool BuildAnimSequencePhysicsBounds(
	UAnimSequence& Sequence,
	USkinnedAsset& SkinnedAsset,
	const FAnimSequenceBoundsSweepSettings& Settings,
	FBoxSphereBounds& OutBounds);
