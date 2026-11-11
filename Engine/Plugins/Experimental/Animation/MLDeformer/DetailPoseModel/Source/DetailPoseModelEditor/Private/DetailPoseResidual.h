// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Math/Vector.h"

namespace UE::DetailPoseModel::Private
{
	void CalculateDetailPoseResiduals(
		TConstArrayView<FVector3f> RawMorphDeltas,
		TConstArrayView<float> MorphWeights,
		TConstArrayView<float> GroundTruthDeltas,
		TArrayView<FVector3f> OutDeltas);
}
