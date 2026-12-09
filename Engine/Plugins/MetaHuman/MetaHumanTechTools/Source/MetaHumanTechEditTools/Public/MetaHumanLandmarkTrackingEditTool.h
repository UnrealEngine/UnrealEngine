// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tools/CharacterEditToolBase.h"

#include "MHTechLandmarkTrackingState.h"
#include "MetaHumanLandmarkTrackingEditTool.generated.h"

#define UE_API METAHUMANTECHEDITTOOLS_API

class UMHTechLandmarkTracker;
class UMHTechTrackerModels;
class USceneCaptureComponent2D;
class UPrimitiveComponent;
class UTexture2D;
class FMHTechCurveController;

/** Explicit capture context. The caller owns the scene and chooses the camera and target components. */
struct FMHTechLandmarkCaptureRequest
{
	TWeakObjectPtr<UWorld> World;
	TArray<TWeakObjectPtr<UPrimitiveComponent>> Components;
	FMHTechTrackingTargetKey Target;
	FTransform TargetTransform = FTransform::Identity;
	FMinimalViewInfo Camera;
	FIntPoint ImageSize = FIntPoint(1024, 1024);
};

/** Independent tracking state tool. Scene references, model instances and viewer caches are never transacted. */
UCLASS(Transient, MinimalAPI)
class UMetaHumanLandmarkTrackingEditTool : public UCharacterEditToolBase
{
	GENERATED_BODY()

public:
	UE_API void Initialize(FName InToolName, const FMHTechLandmarkTrackingState& InitialState);
	UE_API virtual void Shutdown() override;
	/** Models are loaded on demand when the tracking UI attaches, not whenever a character is opened. */
	UE_API void LoadTrackers();
	UE_API bool CanTrack() const;
	UE_API FText GetStatus() const;
	UE_API void SetTarget(const FMHTechTrackingTargetKey& Key, const FTransform& Transform);
	UE_API void DetachTarget();
	UE_API bool CaptureAndTrack(const FMHTechLandmarkCaptureRequest& Request);
	UE_API bool CommitObservation(const FMHTechTrackingTargetKey& Key, const FMHTechTrackingObservation* Observation);
	UE_API void CommitCurveEdits();
	UE_API void ClearObservation();
	UE_API const FMHTechTrackingObservation* GetObservation() const;
	/** A value snapshot for conform; contains no images, viewer objects or mutable controller references. */
	UE_API bool GetConstraintSnapshot(FMHTechLandmarkConstraints& OutConstraints) const;

	const FMHTechLandmarkTrackingState& GetState() const
	{
		return State;
	}

	/**
	 * Replaces the state with one the host holds, such as its asset's after something else edited the asset, and
	 * rebuilds the presentation as undo does. Records no transaction and broadcasts no commit.
	 */
	UE_API void SetState(const FMHTechLandmarkTrackingState& InState);

	TSharedPtr<FMHTechCurveController> GetCurveController() const
	{
		return CurveController;
	}

	UTexture2D* GetTexture() const
	{
		return Texture;
	}

	/** Cancels viewer gestures and rebuilds presentation after target changes, commits and undo. */
	FSimpleMulticastDelegate OnPresentationChanged;

protected:
	virtual void ReconcileAfterUndo() override;

private:
	void RebuildPresentation();
	void ReleaseCapture();
	UPROPERTY()
	FMHTechLandmarkTrackingState State;
	UPROPERTY(Transient, NonTransactional)
	TObjectPtr<UMHTechLandmarkTracker> Tracker;
	UPROPERTY(Transient, NonTransactional)
	TObjectPtr<USceneCaptureComponent2D> Capture;
	UPROPERTY(Transient, NonTransactional)
	TObjectPtr<UTexture2D> Texture;
	// The tracker owns the controller UObject; the shared controller itself is a derived cache.
	TSharedPtr<FMHTechCurveController> CurveController;
	TMap<FString, FMHTechCurvePoints> CommittedCurves;
	FMHTechTrackingTargetKey ActiveTarget;
	FTransform ActiveTransform = FTransform::Identity;
	uint64 ContextRevision = 0;
	FText Status;
	bool bInitialized = false;
	bool bTracking = false;
};

#undef UE_API
