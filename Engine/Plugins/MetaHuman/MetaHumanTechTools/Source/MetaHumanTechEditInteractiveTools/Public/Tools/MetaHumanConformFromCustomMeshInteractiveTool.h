// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tools/CharacterEditInteractiveTool.h"

#include "InteractiveToolBuilder.h"
#include "MHTechTrackingTargetKey.h"
#include "Math/Ray.h"
#include "Tools/MetaHumanConformPreviewProperties.h"
#include "MetaHumanConformFromCustomMeshInteractiveTool.generated.h"

#define UE_API METAHUMANTECHEDITINTERACTIVETOOLS_API

struct FConstStructView;
class UMetaHumanSkeletalMeshEditTool;
class UMetaHumanLandmarkTrackingEditTool;
struct FMHTechLandmarkCaptureRequest;
struct FMHTechLandmarkConstraints;
class UMetaHumanConformTargetScene;
class UMetaHumanConformTargetPreviewMaterialConfig;
class UMetaHumanConformPreview;
class USkeletalMesh;
class USkeletalMeshComponent;
class UMetaHumanCustomMeshContourMechanic;
struct FMetaHumanConformTargetHitResult;

UCLASS(MinimalAPI, PrioritizeCategories = "Target TargetPreview CharacterPreview FacialTracking")
class UMetaHumanConformFromCustomMeshInteractiveToolProperties : public UMetaHumanConformPreviewProperties
{
	GENERATED_BODY()

public:
	/** Select the mesh containing the custom head. */
	UPROPERTY(EditAnywhere, Category = "Target", meta = (AllowedClasses = "/Script/Engine.StaticMesh, /Script/Engine.SkeletalMesh"))
	TSoftObjectPtr<UObject> HeadMesh;

	/** Color of the tracked curves in the image viewer and viewport. */
	UPROPERTY(EditAnywhere, Category = "Facial Tracking", DisplayName = "Curves Color", meta = (HideAlphaChannel))
	FLinearColor CurvesColor = FLinearColor::Green;

	/** Color of the editable tracking points. */
	UPROPERTY(EditAnywhere, Category = "Facial Tracking", DisplayName = "Points Color", meta = (HideAlphaChannel))
	FLinearColor PointsColor = FLinearColor::Yellow;

	/** Size of the editable tracking points. */
	UPROPERTY(
		EditAnywhere, Category = "Facial Tracking", DisplayName = "Points Size", meta = (ClampMin = "1.0", ClampMax = "20.0", UIMin = "1.0", UIMax = "20.0"))
	float PointsSize = 4.0f;
};

UCLASS(MinimalAPI)
class UMetaHumanConformFromCustomMeshInteractiveToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	UE_API virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	UE_API virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	UE_API bool CanBuildToolWithReason(const FToolBuilderState& SceneState, FText& OutReason) const;
	FName ToolName;
	FName LandmarkTrackingToolName = TEXT("LandmarkTracking");
	FName PreviewMaterialToolName;
	FName GrayAppearanceName = TEXT("Gray");
	FText DisplayName;

	UPROPERTY()
	TObjectPtr<const UMetaHumanConformTargetPreviewMaterialConfig> TargetPreviewMaterialConfig;
};

/**
 * Head-only test surface for custom-mesh mechanics. It previews targets but does not solve yet.
 * Input mechanics register ITF behaviors with this tool; only the active editing mechanic may capture
 * a drag. Render/DrawHUD receive the viewport API directly, and queries provide the current camera.
 */
UCLASS(MinimalAPI)
class UMetaHumanConformFromCustomMeshInteractiveTool : public UCharacterEditInteractiveTool
{
	GENERATED_BODY()

public:
	UE_API virtual void Setup() override;
	UE_API virtual void Shutdown(EToolShutdownType ShutdownType) override;
	UE_API virtual void OnTick(float DeltaTime) override;
	UE_API virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	UE_API virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI) override;
	UE_API virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;

	UE_API UMetaHumanSkeletalMeshEditTool* GetEditTool() const;
	UE_API UMetaHumanLandmarkTrackingEditTool* GetLandmarkTrackingEditTool() const;
	UE_API bool BuildLandmarkCaptureRequest(bool bAutoFrame, FMHTechLandmarkCaptureRequest& OutRequest, FText& OutError) const;
	/** Supplies an independent, camera-aware constraint snapshot to the custom-mesh conform caller. */
	UE_API bool GetLandmarkConstraints(FMHTechLandmarkConstraints& OutConstraints) const;
	UE_API USkeletalMesh* GetHeadMesh() const;
	/** Resolves the component displaying the host's current head in the preview world. May be null during rebuild. */
	UE_API USkeletalMeshComponent* GetHeadComponent() const;
	UE_API UWorld* GetPreviewWorld() const;
	UE_API UMetaHumanConformTargetScene* GetTargetScene() const;

	const FMHTechTrackingTargetKey& GetActiveTargetKey() const
	{
		return ActiveTargetKey;
	}

	UE_API IToolsContextQueriesAPI* GetViewportQueries() const;
	UE_API bool HasReadyTarget() const;

	/** ForceEndCapture handlers must cancel rather than commit while this is true. */
	bool IsCancellingInteraction() const
	{
		return bCancellingInteraction;
	}

	UE_API bool HitTestTarget(const FRay& Ray, bool bClosestVertex, FMetaHumanConformTargetHitResult& OutHit) const;
	/** Host picking is in character model space. Transform a viewport ray into that space first. */
	UE_API int32 SelectHeadVertex(const FRay& ModelRay, FVector& OutLocation, FVector& OutNormal) const;
	/** Evaluated head positions/normals in the same character model space as SelectHeadVertex. */
	UE_API bool GetEvaluatedHeadVertices(TArray<FVector3f>& OutVertices, TArray<FVector3f>& OutNormals) const;
	UE_API FBox GetTargetBounds() const;
	UE_API void ClearTarget();
	UE_API void CancelTargetPreview();
	UE_API bool IsTargetPreviewBusy() const;
	UE_API FText GetTargetPreviewStatus() const;

	/** Called before old geometry is released; consumers cancel captures and drop target references here. */
	FSimpleMulticastDelegate OnTargetChanging;
	/** New key/geometry/transform are installed (an invalid key denotes no ready target). */
	FSimpleMulticastDelegate OnTargetChanged;
	FSimpleMulticastDelegate OnTargetPlacementChanged;
	FSimpleMulticastDelegate OnHeadMeshUpdated;
	/** Rebuild from host state after live changes, revert/cancel, commit or undo. */
	FSimpleMulticastDelegate OnEditStateChanged;
	FSimpleMulticastDelegate OnEditStateCommitted;
	FSimpleMulticastDelegate OnContourMechanicChanged;

	UMetaHumanCustomMeshContourMechanic* GetContourMechanic() const
	{
		return ContourMechanic;
	}

	FText DisplayName;
	FName LandmarkTrackingToolName = TEXT("LandmarkTracking");
	FName PreviewMaterialToolName;
	FName GrayAppearanceName = TEXT("Gray");

	UPROPERTY()
	TObjectPtr<UMetaHumanConformFromCustomMeshInteractiveToolProperties> Properties;

	UPROPERTY()
	TObjectPtr<const UMetaHumanConformTargetPreviewMaterialConfig> TargetPreviewMaterialConfig;

protected:
	// Direct integration points for the two forthcoming mechanics. No mechanics are required to launch.
	UE_API virtual void SetupMechanics();
	UE_API virtual void ShutdownMechanics();
	UE_API virtual void TickMechanics(float DeltaTime);
	UE_API virtual void RenderMechanics(IToolsContextRenderAPI* RenderAPI);

	virtual void DrawHUDMechanics(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI)
	{
	}

private:
	UPROPERTY()
	TObjectPtr<UMetaHumanCustomMeshContourMechanic> ContourMechanic;

	void UpdateTargetSelection();
	void CancelActiveInteraction();
	void ReleaseTarget();
	void HandleHostTargetsInvalidated();
	void HandleHeadMeshUpdated(bool bNeedsUpdateComponent);
	void HandleEditStateChanged();
	void HandleEditStateCommitted(FConstStructView Payload);

	UPROPERTY()
	TWeakObjectPtr<UMetaHumanSkeletalMeshEditTool> EditTool;

	UPROPERTY()
	TWeakObjectPtr<UMetaHumanLandmarkTrackingEditTool> LandmarkTrackingTool;

	UPROPERTY()
	TObjectPtr<UMetaHumanConformPreview> Preview;

	FMHTechTrackingTargetKey ActiveTargetKey;
	FDelegateHandle FaceMeshUpdatedHandle;
	FDelegateHandle FaceStateChangedHandle;
	FDelegateHandle CommittedHandle;
	FDelegateHandle TargetsInvalidatedHandle;
	FText StartupError;
	bool bShuttingDown = false;
	bool bHostUnavailable = false;
	bool bCancellingInteraction = false;
};

#undef UE_API
