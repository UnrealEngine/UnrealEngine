// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "NNE.h"
#include "NNEModelData.h"
#include "NNERuntimeCPU.h"
#include "NNERuntimeGPU.h"
#include "MHTechTrackerModels.generated.h"

#define UE_API METAHUMANTECHLANDMARKTRACKING_API

/** Tool-owned transient model loader. No tracker asset or MHA types are required. */
UCLASS(Transient, MinimalAPI)
class UMHTechTrackerModels : public UObject
{
	GENERATED_BODY()

public:
	UE_API UMHTechTrackerModels();
	virtual void BeginDestroy() override;

	TSharedPtr<UE::NNE::IModelInstanceRunSync> FaceDetectorModel;
	TSharedPtr<UE::NNE::IModelInstanceRunSync> FullFaceTrackerModel;
	TSharedPtr<UE::NNE::IModelInstanceRunSync> BrowsDenseTrackerModel;
	TSharedPtr<UE::NNE::IModelInstanceRunSync> EyesDenseTrackerModel;
	TSharedPtr<UE::NNE::IModelInstanceRunSync> NasioLabialsDenseTrackerModel;
	TSharedPtr<UE::NNE::IModelInstanceRunSync> MouthDenseTrackerModel;
	TSharedPtr<UE::NNE::IModelInstanceRunSync> LipzipDenseTrackerModel;
	TSharedPtr<UE::NNE::IModelInstanceRunSync> ChinDenseTrackerModel;
	TSharedPtr<UE::NNE::IModelInstanceRunSync> TeethDenseTrackerModel;
	TSharedPtr<UE::NNE::IModelInstanceRunSync> TeethConfidenceTrackerModel;

	UE_API void SetNNEBackend(const FString& InNNEBackend);
	UE_API FString GetNNEBackend() const;

public:
	UPROPERTY(Transient)
	TSoftObjectPtr<UNNEModelData> FaceDetectorModelData;

	UPROPERTY(Transient)
	TSoftObjectPtr<UNNEModelData> FullFaceTrackerModelData;

	UPROPERTY(Transient)
	TSoftObjectPtr<UNNEModelData> BrowsDenseTrackerModelData;

	UPROPERTY(Transient)
	TSoftObjectPtr<UNNEModelData> EyesDenseTrackerModelData;

	UPROPERTY(Transient)
	TSoftObjectPtr<UNNEModelData> NasioLabialsDenseTrackerModelData;

	UPROPERTY(Transient)
	TSoftObjectPtr<UNNEModelData> MouthDenseTrackerModelData;

	UPROPERTY(Transient)
	TSoftObjectPtr<UNNEModelData> LipzipDenseTrackerModelData;

	UPROPERTY(Transient)
	TSoftObjectPtr<UNNEModelData> ChinDenseTrackerModelData;

	UPROPERTY(Transient)
	TSoftObjectPtr<UNNEModelData> TeethDenseTrackerModelData;

	UPROPERTY(Transient)
	TSoftObjectPtr<UNNEModelData> TeethConfidenceTrackerModelData;

public:
	UE_API bool CanProcess() const;

	UE_API void LoadTrackers(bool bInShowProgressNotification, TFunction<void(bool)>&& Callback);

	UE_API void CancelLoadTrackers();

	UE_API bool LoadTrackersSynchronous();

	UE_API bool IsLoadingTrackers() const;

	/** Whether the configured model data and all required model instances are available for the selected backend. */
	UE_API bool AreTrackerModelsLoaded() const;

private:
	friend class FMHTechTrackerAsyncLoadTest;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UNNEModelData>> LoadedTrackerModelData;

	TArray<TSharedPtr<UE::NNE::IModelInstanceRunSync>> LoadedTrackerModels;

	// Backend that created the published instances; the selected console-variable backend may change.
	FString LoadedTrackerBackend;
	FString NNEBackend;

	TWeakPtr<class SNotificationItem> LoadNotification;
	TSharedPtr<struct FStreamableHandle> TrackersLoadHandle;
	TSharedPtr<struct FMHTechModelLoad> ActiveTrackerLoad;
	TArray<TFunction<void(bool)>> TrackerLoadCallbacks;

	TArray<TSoftObjectPtr<UNNEModelData>> GetTrackerModelData() const;
	TArray<TSharedPtr<UE::NNE::IModelInstanceRunSync>> GetTrackerModels() const;
	bool SetTrackerModels();
	void ResetTrackerModels();
	bool PrepareTrackerModels(FMHTechModelLoad& Load);
	void PublishTrackerModels(FMHTechModelLoad& Load);
	void StartTrackerModelLoad(const TSharedRef<FMHTechModelLoad>& Load);
	void CompleteTrackerModelLoad(const TSharedRef<FMHTechModelLoad>& Load, bool bSucceeded);

	TArray<FSoftObjectPath> GetTrackerModelDataAsSoftObjectPaths() const;

	bool CreateTrackerModels();
};

#undef UE_API
