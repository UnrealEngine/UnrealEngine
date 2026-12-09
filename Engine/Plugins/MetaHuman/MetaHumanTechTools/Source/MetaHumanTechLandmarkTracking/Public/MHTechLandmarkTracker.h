// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "MHTechCurveController.h"
#include "MHTechTrackerModels.h"
#include "Pipeline/Pipeline.h"
#include "MHTechLandmarkTracker.generated.h"

#define UE_API METAHUMANTECHLANDMARKTRACKING_API

struct FFrameTrackingContourData;

UCLASS(MinimalAPI)
class UMHTechLandmarkTracker : public UObject
{
	GENERATED_BODY()

public:
	/** The owner provides a model loader before loading or processing images. */
	UE_API void Initialize(UMHTechTrackerModels* InTrackerAsset);

	UE_API void LoadTrackers();
	UE_API void CancelLoadTrackers();
	UE_API bool IsReady() const;
	UE_API void InitializeContourData(int32 InWidth, int32 InHeight);

	UE_API FFrameTrackingContourData TrackImage(const TArray<FColor>& InImageData, int32 InWidth, int32 InHeight);

	UE_API TMap<FString, TArray<FVector2D>> GetTrackingContours(const FFrameTrackingContourData& TrackingContourData) const;

	TSharedPtr<FMHTechCurveController> GetCurveDataController() const
	{
		return CurveDataController;
	}

private:
	UPROPERTY()
	TObjectPtr<UMHTechTrackerModels> FaceContourTracker;

	UPROPERTY()
	TObjectPtr<UMHTechContourState> ContourData;

	TSharedPtr<FMHTechCurveController> CurveDataController;
	TUniquePtr<UE::MetaHuman::Pipeline::FPipeline> TrackPipeline;
	FVector2D TrackingImageSize = FVector2D::ZeroVector;
};

#undef UE_API
