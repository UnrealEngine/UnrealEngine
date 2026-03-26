// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InteractionMechanic.h"
#include "Engine/World.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SplineComponent.h"
#include "MetaHumanCharacterEditorLandmarkTracker.h"
#include "MetaHumanCharacterEditorMeshImportTargetScene.h"

#include "MetaHumanCharacterEditorMeshTargetContourMechanic.generated.h"

UCLASS(MinimalAPI)
class UMeshTargetContourMechanic : public UInteractionMechanic
{
	GENERATED_BODY()
	
public:
	virtual void Setup(UInteractiveTool* InParentTool) override;
	virtual void Shutdown() override;
	
	void Initialize(TObjectPtr<UMetaHumanCharacter> InMetaHumanCharacter, TObjectPtr<UMetaHumanCharacterEditorMeshImportTargetScene> InMeshTargetScene);
	TSharedPtr<FMetaHumanCurveDataController> GetCurveDataController() const;
	UTextureRenderTarget2D* GetRenderTarget() const;

	bool TrackFaceInCurrentView(const FVector& InMeshOffset);
	bool TrackFaceWithAutoFraming(const FVector& InMeshOffset);
	void GetTrackingResults(FMinimalViewInfo& OutCameraTransform, FIntPoint& OutImageSize, TMap<FString, FTrackingPoints>& OutCurvePoints) const;

	bool HasManualTrackingResults() const { return bHasManualTrackingResults; }

	void Clear();
	
	void UpdateComponentTransform();
	
	virtual void Render(IToolsContextRenderAPI* InRenderAPI) override;
	
protected:
	FVector2D GetImageSize() const;
	void Set2DContourData(const FFrameTrackingContourData& InTrackingContours);
	void ProjectTo3DPoints();

protected:
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacter> MetaHumanCharacter;
	
	UPROPERTY()
	TObjectPtr<UWorld> TargetWorld;
	
	UPROPERTY()
	TObjectPtr<USceneCaptureComponent2D> SceneCaptureComponent;
	
	UPROPERTY()
	int32 DefaultTrackingImageWidth = 2048;
	
	UPROPERTY()
	int32 DefaultTrackingImageHeight = 2048;
	
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorLandmarkTracker> LandmarkTracker;
	
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorMeshImportTargetScene> MeshTargetScene;
	
	UPROPERTY()
	TObjectPtr<AInternalToolFrameworkActor> SplinesActor;
	
	UPROPERTY()
	TMap<FString, TObjectPtr<USplineComponent>> ContourSplines;
	
	UPROPERTY()
	FMinimalViewInfo CapturedViewInfo;
	
	UPROPERTY()
	FVector CapturedMeshOffset;

	TMap<FString, TArray<FVector2D>> TrackingContours;
	TMap<FString, TArray<FVector>> TrackingContours3D;
	FTransform TargetComponentTransform;

	// Potentially user may want to have access to this variable, maybe to compare manual and auto results in one tool session
	bool bHasManualTrackingResults = false;

	FBox CalculateHeadBounds() const;
};