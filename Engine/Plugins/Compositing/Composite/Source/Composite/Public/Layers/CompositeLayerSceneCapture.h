// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CompositeLayerBase.h"
#include "CompositeSpawnableBinding.h"

#include "CompositeLayerSceneCapture.generated.h"

#define UE_API COMPOSITE_API

class AActor;
class UCompositeSceneCapture2DComponent;
class UPrimitiveComponent;
class USceneCaptureComponent2D;

/** Capture settings controlling the managed scene capture component's rendering configuration. */
UENUM(BlueprintType)
enum class ECompositeSceneCaptureSettings : uint8
{
	CustomRenderPass UMETA(DisplayName = "Unlit (Custom Render Pass)", ToolTip = "Fastest unlit capture inlined into the main renderer (bRenderInMainRenderer = true, CaptureSource = SceneColor HDR). Shares main view resources; lighting and post-processing are disabled. Requires Camera Mode to be Main View."),
	Performance UMETA(DisplayName = "Performance", ToolTip = "Lowest-cost lit scene capture: disables Lumen Global Illumination and Reflections, Ray Tracing, and Temporal AA. Capture Source follows the Composite Actor's Main Render Output."),
	Default UMETA(DisplayName = "Default", ToolTip = "Balanced lit scene capture: enables Lumen Global Illumination and Reflections (Hit Lighting, screen traces disabled), Ray Tracing, and Temporal AA. Capture Source follows the Composite Actor's Main Render Output."),
	Cinematic UMETA(DisplayName = "Cinematic", ToolTip = "Highest-fidelity lit scene capture to match the main viewport: enables Lumen Global Illumination and Reflections (Hit Lighting, screen traces enabled, full surface cache resolution), Ray Tracing, and Temporal AA. Capture Source follows the Composite Actor's Main Render Output."),
	Custom UMETA(DisplayName = "Custom", ToolTip = "Reveals Scene Capture Settings below and preserves manual overrides on the managed scene capture component (including Capture Source, Render in Main Renderer, Post Process Settings, and Show Flags)."),
};

/** Camera source controlling the managed scene capture component's viewpoint and projection. */
UENUM(BlueprintType)
enum class ECompositeSceneCaptureCameraMode : uint8
{
	MainView UMETA(DisplayName = "Main View", ToolTip = "Mirror the active main viewport camera (bMainViewCamera = true). Required for Custom Render Pass."),
	CameraActor UMETA(DisplayName = "Camera Actor", ToolTip = "Follow an existing Camera Actor's transform and projection (supports CineCameraActor and Sequencer spawnables). Falls back to Main View when no valid camera is assigned."),
	Manual UMETA(DisplayName = "Manual", ToolTip = "Disable camera mirroring and control the managed Scene Capture component's transform and projection directly."),
};

/**
 * Layer that renders selected primitives through a scene capture (or inlined custom render pass) and merges the result.
 * By default, registered primitives are hidden from the main render while active so they are rendered exclusively into this capture.
 */
UCLASS(MinimalAPI, BlueprintType, Blueprintable, EditInlineNew, CollapseCategories, meta = (DisplayName = "Scene Capture"))
class UCompositeLayerSceneCapture : public UCompositeLayerBase
{
	GENERATED_BODY()

public:
	/** Constructor. */
	UE_API UCompositeLayerSceneCapture(const FObjectInitializer& ObjectInitializer);
	
	/** Destructor. */
	UE_API virtual ~UCompositeLayerSceneCapture();
	
	UE_API virtual void OnRenderingStateChange(ECompositeStateChangeType ChangeType) override;
	UE_API virtual void OnRemoved(ACompositeActor* LastOwner) override;

	//~ Begin UObject Interface
	UE_API virtual void Serialize(FArchive& Ar) override;
	UE_API virtual void PostLoad() override;
	UE_API virtual void BeginDestroy() override;

#if WITH_EDITOR
	UE_API virtual void PreEditChange(FProperty* PropertyAboutToChange) override;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual void PreEditUndo() override;
	UE_API virtual void PostEditUndo() override;
	UE_API virtual void PostTransacted(const FTransactionObjectEvent& TransactionEvent) override;
#endif
	//~ End UObject Interface

	/** End-of-frame update callback. */
	UE_API virtual void OnEndOfFrameUpdate(UWorld* InWorld) override;

	UE_API virtual void SetIsEnabled(bool bInEnabled) override;
	UE_API virtual bool GetIsActive() const override;
	UE_API virtual FCompositeCorePassProxy* GetProxy(const UE::CompositeCore::FPassInputDecl& InputDecl, FCompositeTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator) const override;

	/** Get actors rendered into the scene capture. */
	UFUNCTION(BlueprintGetter)
	UE_API const TArray<TSoftObjectPtr<AActor>> GetActors() const;

	/** Set actors rendered into the scene capture. */
	UFUNCTION(BlueprintSetter)
	UE_API void SetActors(TArray<TSoftObjectPtr<AActor>> InActors);

	/** Get whether the scene capture is rendered as a custom render pass. */
	UE_DEPRECATED(6.0, "Use GetSettings() == ECompositeSceneCaptureSettings::CustomRenderPass instead.")
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Composite", meta = (DeprecatedFunction, DeprecationMessage = "Use GetSettings instead."))
	UE_API bool IsCustomRenderPass() const;

	/** Set whether the scene capture is rendered as a custom render pass. */
	UE_DEPRECATED(6.0, "Use SetSettings(ECompositeSceneCaptureSettings::CustomRenderPass) instead.")
	UFUNCTION(BlueprintCallable, Category = "Composite", meta = (DeprecatedFunction, DeprecationMessage = "Use SetSettings instead."))
	UE_API void SetCustomRenderPass(bool bInIsFastRenderPass);

	/** Get the settings controlling the managed scene capture component. */
	UFUNCTION(BlueprintGetter)
	ECompositeSceneCaptureSettings GetSettings() const { return Settings; }

	/** Set the settings controlling the managed scene capture component. */
	UFUNCTION(BlueprintSetter)
	UE_API void SetSettings(ECompositeSceneCaptureSettings InSettings);

	/** Get the camera mode controlling the managed scene capture component's viewpoint and projection. */
	UFUNCTION(BlueprintGetter)
	ECompositeSceneCaptureCameraMode GetCameraMode() const { return CameraMode; }

	/** Set the camera mode controlling the managed scene capture component's viewpoint and projection. */
	UFUNCTION(BlueprintSetter)
	UE_API void SetCameraMode(ECompositeSceneCaptureCameraMode InCameraMode);

	/** Get the camera actor followed when CameraMode is CameraActor. */
	UFUNCTION(BlueprintGetter)
	const TSoftObjectPtr<AActor>& GetCameraActor() const { return CameraActor; }

	/** Set the camera actor followed when CameraMode is CameraActor. */
	UFUNCTION(BlueprintSetter)
	UE_API void SetCameraActor(const TSoftObjectPtr<AActor>& InCameraActor);

	/** Clear CameraActor and any stored Sequencer spawnable binding. Use this instead of SetCameraActor(nullptr) to fully clear; SetCameraActor(nullptr) preserves the binding across Sequencer despawns. */
	UFUNCTION(BlueprintCallable, Category = "Composite")
	UE_API void ClearCameraActor();

	/** Returns true if CameraActor has a stored Sequencer spawnable binding. */
	bool HasCameraSpawnableBinding() const { return CameraSpawnableBinding.IsValid(); }

	/** Detect if InActor is a Sequencer spawnable and store its binding info for CameraActor. */
	UE_API void DetectAndStoreCameraSpawnableBinding(AActor* InActor);

	/** Returns true when this layer is configured to render in the main renderer as a Custom Render Pass (via Settings or Custom bRenderInMainRenderer override). */
	UE_API bool IsUsingCustomRenderPass() const;

	/** Get whether registered meshes are marked as visible in scene capture only. */
	UFUNCTION(BlueprintGetter)
	UE_API bool IsVisibleInSceneCaptureOnly() const;

	/** Set whether registered meshes are marked as visible in scene capture only. */
	UFUNCTION(BlueprintSetter)
	UE_API void SetVisibleInSceneCaptureOnly(bool bInVisible);

	/** Get the render target resolution for the scene capture. */
	UFUNCTION(BlueprintGetter)
	UE_API FIntPoint GetRenderTargetResolution() const { return RenderTargetResolution; }

	/** Set the render target resolution for the scene capture. */
	UFUNCTION(BlueprintSetter)
	UE_API void SetRenderTargetResolution(FIntPoint InRenderTargetResolution);

	/** Access (creating if needed) the actor-managed scene capture component for this layer. */
	UFUNCTION(BlueprintCallable, Category = "Composite")
	UE_API UCompositeSceneCapture2DComponent* GetSceneCaptureComponent();

private:

	enum class ESceneCaptureInitMode : uint8
	{
		None,
		ApplySettingsIfCreated,
	};

	enum class ERestoreVisibilityMode : uint8
	{
		IfManaged,
		Force,
	};

	/** Access the actor-managed scene capture component, optionally applying Settings and CaptureSource on first creation. */
	UCompositeSceneCapture2DComponent* FindOrCreateSceneCaptureComponent(ESceneCaptureInitMode InInitMode = ESceneCaptureInitMode::ApplySettingsIfCreated) const;

	/** Returns true when this layer is enabled, owned by a valid composite actor, and that actor is actively rendering. */
	bool IsRendering() const;

	/** Collect actors currently claimed by other active scene capture layers or geometry masking passes. */
	void CollectActorsClaimedByOtherLayers(TSet<const AActor*>& OutClaimedActors, const ACompositeActor* InExcludedOwner = nullptr) const;

	/** Update scene capture visibility on registered mesh actors primitives. */
	void UpdatePrimitiveVisibilityState(bool bInVisibleInSceneCaptureOnly, const ACompositeActor* InExcludedOwner = nullptr) const;

	/** Restore scene capture visibility on registered mesh actors primitives. */
	void RestorePrimitiveVisibilityState(ERestoreVisibilityMode InMode = ERestoreVisibilityMode::IfManaged, const ACompositeActor* InExcludedOwner = nullptr) const;

	/** Apply actor-change side effects (visibility, scene capture update) without touching spawnable bindings. */
	void SetActorsInternal(TArray<TSoftObjectPtr<AActor>> InActors);

	/** Synchronize CaptureSource and bRenderInMainRenderer with Settings and the composite actor's MainRenderOutput. */
	void UpdateCaptureSource(UCompositeSceneCapture2DComponent& InCaptureComponent) const;

	/** Apply the active Settings to the managed scene capture component. */
	void ApplySettings(UCompositeSceneCapture2DComponent& InCaptureComponent) const;

	/** Synchronize camera mode, view owner, transform, and projection on the managed scene capture component. */
	void UpdateCameraSettings(UCompositeSceneCapture2DComponent& InCaptureComponent) const;

	/**
	 * List of actors to be rendered from the scene capture.
	 *
	 * Automatically sets the scene capture's ShowOnlyComponents when updated.
	*/
	UPROPERTY(EditAnywhere, BlueprintGetter = GetActors, BlueprintSetter = SetActors, Category = "Composite", meta = (AllowPrivateAccess = true))
	TArray<TSoftObjectPtr<AActor>> Actors;

	/** Parallel spawnable binding data for the Actors array. */
	UPROPERTY()
	FCompositeSpawnableBindings SpawnableBindings;

#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(5.8, "CachedVisibilityInSceneCapture is now deprecated.")
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "CachedVisibilityInSceneCapture is now deprecated."))
	TMap<TWeakObjectPtr<UPrimitiveComponent>, bool> CachedVisibilityInSceneCapture;

	UE_DEPRECATED(6.0, "bCustomRenderPass is now deprecated, use Settings = ECompositeSceneCaptureSettings::CustomRenderPass instead.")
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "bCustomRenderPass is now deprecated, use Settings instead."))
	bool bCustomRenderPass_DEPRECATED;
#endif

	/** Render target resolution for the scene capture. */
	UPROPERTY(EditAnywhere, BlueprintGetter = GetRenderTargetResolution, BlueprintSetter = SetRenderTargetResolution, Interp, Category = "Composite", meta = (AllowPrivateAccess = true))
	FIntPoint RenderTargetResolution;

	/** Visibility setting applied to registered actors while the layer and composite actor are active. By default, registered meshes are hidden from the main render. */
	UPROPERTY(EditAnywhere, BlueprintGetter = IsVisibleInSceneCaptureOnly, BlueprintSetter = SetVisibleInSceneCaptureOnly, Category = "Composite", meta = (AllowPrivateAccess = true))
	bool bVisibleInSceneCaptureOnly;

	/** Settings controlling the managed scene capture component's rendering configuration. */
	UPROPERTY(EditAnywhere, BlueprintGetter = GetSettings, BlueprintSetter = SetSettings, Category = "Composite", meta = (AllowPrivateAccess = true))
	ECompositeSceneCaptureSettings Settings;

	/** Camera source controlling the managed scene capture component's viewpoint and projection. */
	UPROPERTY(EditAnywhere, BlueprintGetter = GetCameraMode, BlueprintSetter = SetCameraMode, Category = "Composite", AdvancedDisplay, meta = (AllowPrivateAccess = true))
	ECompositeSceneCaptureCameraMode CameraMode;

	/** Camera actor followed by the scene capture when CameraMode is set to CameraActor. */
	UPROPERTY(EditAnywhere, BlueprintGetter = GetCameraActor, BlueprintSetter = SetCameraActor, Interp, Category = "Composite", AdvancedDisplay, meta = (AllowPrivateAccess = true, EditCondition = "CameraMode == ECompositeSceneCaptureCameraMode::CameraActor", EditConditionHides))
	TSoftObjectPtr<AActor> CameraActor;

	/** Spawnable binding for CameraActor so Sequencer spawnable cameras resolve across reloads. */
	UPROPERTY()
	FCompositeSpawnableBinding CameraSpawnableBinding;

	/** Cached weak pointer to the managed scene capture component to detect recreation. */
	mutable TWeakObjectPtr<UCompositeSceneCapture2DComponent> CachedCaptureComponent;

	/** Last synced camera state used to flag bCameraCutThisFrame when switching viewpoints and avoid clobbering manual projection overrides. */
	mutable bool bLastSyncedMainViewCamera = true;
	mutable bool bAppliedCustomProjectionMatrix = false;
	mutable TWeakObjectPtr<const AActor> LastSyncedCameraActor;

#if WITH_EDITORONLY_DATA
	/** Migrate deprecated serialized properties based on the archive's FCompositeCustomVersion. */
	void MigrateDeprecatedProperties(int32 InCompositeCustomVersion);
#endif

	friend class FCompositeLayerSceneCaptureCustomization;
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
	friend struct FCompositeSceneCaptureLayerTests;
#endif
};

#undef UE_API

