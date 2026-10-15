// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"

#include "UAFLoadAnimDatabasePoseAnimOp.generated.h"

#define UE_API UAFANIMGEN_API

namespace UE::AnimDatabase
{
	struct FPoseData;
}

namespace UE::UAF
{
	// Push a pose onto the stack from the provided AnimDatabase pose data.
	USTRUCT()
	struct FUAFLoadAnimDatabasePoseAnimOp : public FUAFAnimOp
	{
		GENERATED_BODY()
		UAF_DECLARE_ANIMOP(FUAFLoadAnimDatabasePoseAnimOp)

		UE_API FUAFLoadAnimDatabasePoseAnimOp();
		UE_API virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;

		// Sets the source AnimDatabase pose data to load the pose from
		UE_API void SetPoseData(const TSharedPtr<UE::AnimDatabase::FPoseData>& InPoseData, const TArrayView<const FName> InBoneNames, const TArrayView<const int32> InBoneIndices);

		// Sets the Delta Time used to produce the root motion delta
		UE_API void SetDeltaTime(float InDeltaTime);

	private:

		// List of Bone Names associated with every AnimDatabasePose bone index
		TArray<FName> BoneNames;

		// Bone indices from the AnimDatabasePose which are actually contained in the provided PoseData
		TArray<int32> BoneIndices;

		// AnimDatabase pose data to push onto the stack
		TSharedPtr<UE::AnimDatabase::FPoseData> PoseData;

		// DeltaTime for the pose data. This is required to produce root motion delta.
		float DeltaTime = 0.0f;
	};
}

#undef UE_API
