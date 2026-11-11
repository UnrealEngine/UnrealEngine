// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/ParallelFor.h"
#include "Containers/ArrayView.h"
#include "Math/Transform.h"

class UAnimSequence;
class USkeleton;

namespace UE::MLDeformer::TrainingDataProcessor
{
	/** Sample sequence frames in order with independent retarget caches for each task. */
	void SampleAnimationFrames(
		const UAnimSequence& AnimSequence,
		const USkeleton& Skeleton,
		TArrayView<FTransform3f> OutTransforms,
		EParallelForFlags Flags = EParallelForFlags::None);
}
