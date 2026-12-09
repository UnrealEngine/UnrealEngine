// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Chaos/CacheCollection.h"
#include "Dataflow/DataflowEditor.h"
#include "Dataflow/DataflowEditorPreviewSceneBase.h"
#include "Dataflow/DataflowSimulationGenerator.h"
#include "StructUtils/PropertyBag.h"

#include "DataflowSimulationScene.generated.h"

#define UE_API DATAFLOWEDITOR_API

class AActor;
class FFleshCollection;
class UDataflowEditor;
class UDeformableTetrahedralComponent;
class UGeometryCache;
class UFleshDynamicAsset;
class USkeletalMesh;
class USkeletalMeshComponent;
class UStaticMesh;

DECLARE_EVENT(UDataflowSimulationSceneDescription, FDataflowSimulationSceneDescriptionChanged)

/** What the simulation viewport is currently displaying, set by the last user action. */
enum class EDataflowPreviewMode : uint8
{
	Animation,			// Animated pose only; no cache playback active.
	CachePlayback,		// Replaying the recorded cache (timeline scrub / cache transport / async recording).
	LiveSimulation,		// Running the live solver (start / step / stop).
	Recording			// Synchronous recording: live solver running while writing into the cache.
};

UCLASS(MinimalAPI)
class UDataflowSimulationSettings : public UDataflowEditorSettings
{
public:
	GENERATED_BODY()

	UPROPERTY()
	bool bIsSimulationPlayingByDefault = false;

	UPROPERTY()
	bool bIsAsyncCachingSupported = false;

	UPROPERTY()
	bool bIsAsyncCachingEnabledByDefault = false;

	UPROPERTY()
	bool bIsGeometryCacheOutputSupported = false;

	UPROPERTY()
	bool bIsStopCacheOnNonFiniteSupported = false;

	UPROPERTY()
	bool bIsRestartSimulationSupported = true;
};

UCLASS(MinimalAPI)
class UDataflowSimulationSceneDescription : public UObject
{
public:
	GENERATED_BODY()

	FDataflowSimulationSceneDescriptionChanged DataflowSimulationSceneDescriptionChanged;

	UDataflowSimulationSceneDescription()
	{
		SetFlags(RF_Transactional);
	}

	/** Set the simulation scene */
	UE_API void SetSimulationScene(class FDataflowSimulationScene* SimulationScene);

	/** Set the Blueprint. */
	UE_API void SetBlueprintClass(TSubclassOf<AActor> InBlueprintClass);

	/** Return the Blueprint. */
	UE_API const TSubclassOf<AActor>& GetBlueprintClass() const;

	/** Caching blueprint actor class to spawn */
	UE_DEPRECATED(5.8, "Use the SetBlueprintClass setter/getter instead as to get correct operations.")
	UPROPERTY(EditAnywhere, Setter = SetBlueprintClass, Getter = GetBlueprintClass, Category = "Scene")
	TSubclassOf<AActor> BlueprintClass;

	UPROPERTY(EditAnywhere, Category = "Scene|BlueprintVariables", Meta = (FixedLayout, ShowOnlyInnerProperties))
	FInstancedPropertyBag BlueprintVariables;

	/** Blueprint actor transform */
	UPROPERTY(EditAnywhere, Category = "Scene")
	FTransform BlueprintTransform = FTransform::Identity;

	UPROPERTY(EditAnywhere, Category = "Viewport")
	bool bPauseSimulationViewportWhenPlayingInEditor = true;

	UPROPERTY(EditAnywhere, Category = "Viewport")
	bool bPauseSimulationViewportWhenNotFocused = true;

	/** Caching asset to be used to record the simulation  */
	UPROPERTY(EditAnywhere, Category="Caching", DisplayName="Cache Collection")
	TObjectPtr<UChaosCacheCollection> CacheAsset = nullptr;

	/** Caching params used to record the simulation */
	UPROPERTY(EditAnywhere, Category="Caching")
	FDataflowPreviewCacheParams CacheParams;

	UPROPERTY()
	bool bIsGeometryCacheOutputSupported = false;

	/** True when the previewed component bakes its own render mesh (as cloth does for example) rather than an embedded mesh replayed from a Chaos cache. */
	UFUNCTION()
	bool IsSelfGeometryCacheSource() const;

	/**
	 * Geometry cache asset written by Generate Geometry Cache. The result is standalone: it references neither
	 * this asset nor the Cache Collection.
	 */
	UPROPERTY(EditAnywhere, Category = "Geometry Cache", DisplayName="Geometry Cache", meta=(EditCondition = "bIsGeometryCacheOutputSupported && (CacheAsset != nullptr || IsSelfGeometryCacheSource())", EditConditionHides))
	TObjectPtr<UGeometryCache> GeometryCacheAsset = nullptr;

	/** Skeletal mesh interpolated from simulation. This should match the SkeletalMesh used in GenerateSurfaceBindings node */
	UPROPERTY(EditAnywhere, Category = "Geometry Cache", meta = (EditCondition = "bIsGeometryCacheOutputSupported && !IsSelfGeometryCacheSource() && CacheAsset != nullptr && EmbeddedStaticMesh == nullptr", EditConditionHides))
	TObjectPtr<USkeletalMesh> EmbeddedSkeletalMesh = nullptr;

	/** Static mesh interpolated from simulation. This should match the Static mesh used in GenerateSurfaceBindings node */
	UPROPERTY(EditAnywhere, Category = "Geometry Cache", meta = (EditCondition = "bIsGeometryCacheOutputSupported && !IsSelfGeometryCacheSource() && CacheAsset != nullptr && EmbeddedSkeletalMesh == nullptr", EditConditionHides))
	TObjectPtr<UStaticMesh> EmbeddedStaticMesh = nullptr;

	/**
	 * Writes the simulated render mesh into the geometry cache asset. 
	 * An asset that is its own render target, such as cloth, is simulated over Caching -> Time Range at Caching -> Frame Rate and does not use the Cache Collection; 
	 * anything else replays its embedded mesh from the recorded Chaos cache.
	 */
	UFUNCTION(CallInEditor, Category = "Geometry Cache")
	UE_API void GenerateGeometryCache();

	/** Creates a new geometry cache file */
	UFUNCTION(CallInEditor, Category = "Geometry Cache")
	UE_API void NewGeometryCache();

	/** Creates, or loads if it exists, the geometry cache at PackageName and makes it the one Generate Geometry Cache writes. */
	UGeometryCache* CreateGeometryCache(const FString& PackageName);

	/** Generate Geometry Cache without the notifications. OutMessage is the success message, or the error on failure. */
	bool TryGenerateGeometryCache(FText& OutMessage);

	/** Visibility of the skeletal mesh */
	UPROPERTY(EditAnywhere, Category = "Skeletal Mesh")
	bool bSkeletalMeshVisibility = true;
private:

	//~ UObject Interface
	virtual void PreEditChange(class FProperty* PropertyAboutToChange) override;
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostTransacted(const FTransactionObjectEvent& TransactionEvent) override;
	virtual void BeginDestroy() override;

	void OnBlueprintClassPreChanged();
	void OnBlueprintClassPostChanged();
	void UpdateBlueprintVariables(class UBlueprint* Blueprint);
	void RegisterOnBlueprintCompiledDelegate();
	void UnregisterOnBlueprintCompiledDelegate();

	/** Simulation scene linked to that descriptor. Null once that scene has been destroyed, since this object can outlive it in the transaction buffer. */
	class FDataflowSimulationScene* SimulationScene = nullptr;

	/** Render geometry positions from interpolation */
	TArray<TArray<FVector3f>> RenderPositions;
};

/**
 * Dataflow simulation scene holding all the dataflow content components
 */
class FDataflowSimulationScene : public FDataflowPreviewSceneBase
{
public:

	UE_API FDataflowSimulationScene(FPreviewScene::ConstructionValues ConstructionValues, UDataflowEditor* Editor);
	
	// FGCObject interface
	UE_API virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	
	UE_API virtual ~FDataflowSimulationScene();

	/** Functions that will be triggered when objects will be reinstanced (BP compilation) */
	UE_API void OnObjectsReinstanced(const TMap<UObject*, UObject*>& ObjectsMap);

	/** Tick data flow scene */
	UE_API virtual void TickDataflowScene(const float DeltaSeconds) override;
	
	/** Check if the preview scene can run simulation */
	virtual bool CanRunSimulation() const override { return true; }

	/** Get the bounding box for the selected components or the entire sim scene */
	UE_API virtual FBox GetBoundingBox() const override;

	/** Get the scene description used in the preview scene widget */
	UDataflowSimulationSceneDescription* GetPreviewSceneDescription() const { return SceneDescription; }

	/** Create all the simulation world components and instances */
	UE_API void CreateSimulationScene();

	/** Reset all the simulation world components and instances */
	UE_API void ResetSimulationScene();

	/** Pause the simulation */
	UE_API void PauseSimulationScene() const;

	/** Start the simulation */
	UE_API void StartSimulationScene() const;

	/** Step the simulation */
	UE_API void StepSimulationScene() const;
	
	/** Gets whether the simulation is running */
	UE_API bool IsSimulationEnabled() const;

	/** Sets whether the simulation should be enabled or not */
	UE_API void SetSimulationEnabled(bool bEnable) const;

	/** Check if caching is enabled or not */
	UE_API bool HasCachingEnabled() const;

	/** Rebuild the simulation scene */
	UE_API void RebuildSimulationScene();

	/** Check if there is something to render */
	bool HasRenderableGeometry() { return true; }

	/** Update Scene in response to the SceneDescription changing */
	UE_API void SceneDescriptionPropertyChanged(const FName& PropertyName);

	/** Record the simulation cache */
	UE_API void RecordSimulationCache();

	/** Update the simulation cache */
	UE_API void UpdateSimulationCache();

	/** Get the simulation time range */
	const FVector2f& GetTimeRange() const {return TimeRange;}

	/** Set the simulation time range */
	void SetTimeRange(const FVector2f& NewTimeRange);

	/** Get the number of frames */
	const int32& GetNumFrames() const {return NumFrames;}

	/** Get the frame rate */
	const int32 GetFrameRate() const { return SceneDescription->CacheParams.FrameRate; }

	/** Get the subframe rate */
	const int32 GetSubframeRate() const { return SceneDescription->CacheParams.SubframeRate; }

	/** Get delta time */
	float GetDeltaTime() const { return DeltaTime; }

	/** Simulation time used to drive the cache loading */
	float SimulationTime = 0.0f;

	/** Previous simulation time */
	float PreviousTime = 0.0f;
	
	/** Preview actor accessors */
	TObjectPtr<AActor> GetPreviewActor() { return PreviewActor; }
	const TObjectPtr<AActor> GetPreviewActor() const { return PreviewActor; }

	/** LOD for preview actor components */
	UE_API void SetPreviewLOD(int32 InLOD);
	UE_API int32 GetPreviewLOD() const;

	/** Check if the simulation is locked or not */
	bool IsSimulationLocked() const  {return bIsSimulationLocked;}

	/** Check if a cache is currently being recorded (sync viewport recording or async generator). */
	UE_API bool IsRecordingCache() const;

	/** Stop an in-progress recording. No-op if nothing is recording. */
	UE_API void StopRecordingCache();

	/** What the viewport is currently displaying, set by the last user action (drives the viewport mode indicator). */
	EDataflowPreviewMode GetPreviewMode() const { return PreviewMode; }

	/** Set the current preview mode (called from the live-sim, scrub, and record actions). */
	void SetPreviewMode(EDataflowPreviewMode InPreviewMode) { PreviewMode = InPreviewMode; }

	/** Set the locked simulation flag */
	void SetSimulationLocked(const bool bSimulationLocked);

	/** Whether the (single) cache track ( playback ) is currently enabled */
	UE_API bool IsCacheTrackEnabled() const;

	/** Toggle cache playback for the whole cache manager and re-apply the preview mode/lock policy. */
	UE_API void SetCacheTrackEnabled(bool bEnabled);

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnTimeRangeUpdated, const FDataflowSimulationScene&);
	FOnTimeRangeUpdated OnTimeRangeUpdated;

private:
	friend UDataflowSimulationSceneDescription;

	/** Bind the scene selection to the components */
	UE_API void BindSceneSelection();

	/** Unbind the scene selection from the components */
	UE_API void UnbindSceneSelection();

	/** Sync the blueprint preview properties with the edited asset. */
	void ReadPreviewPropertiesFromDataflowOwner();

	/** Sync the blueprint preview properties with the edited asset. */
	void WritePreviewPropertiesToDataflowOwner() const;

	void UpdateTimelinedataFromAnimations();

	/** Recompute NumFrames from TimeRange. */
	void RecomputeNumFrames();

	/** Recompute NumFrames from TimeRange and broadcast OnTimeRangeUpdated. */
	void BroadcastTimeRangeUpdated();

#if WITH_EDITOR
	/** Called when any UObject property changes - filters for animation changes on our editor content */
	void OnEditorContentPropertyChanged(UObject* Object, struct FPropertyChangedEvent& Event);
#endif

	/** Simulation scene description */
	TObjectPtr<UDataflowSimulationSceneDescription> SceneDescription;

	/** Simulation generator to record the simulation result */
	TSharedPtr<UE::Dataflow::FDataflowSimulationGenerator> SimulationGenerator;

	/** Cache time range in seconds */
	FVector2f TimeRange;

	/** Number of cache frames */
	int32 NumFrames;

	/** Delta time (1/fps) */
	float DeltaTime;

	/** Last context time stamp for which we regenerated the world */
	UE::Dataflow::FTimestamp LastTimeStamp = UE::Dataflow::FTimestamp::Invalid;

	/** Preview actor that will will be used to visualize the result of the simulation graph */
	TObjectPtr<AActor> PreviewActor;

	/** Handle for the delegate */
	FDelegateHandle OnObjectsReinstancedHandle;

#if WITH_EDITOR
	/** Handle for the object property changed delegate to detect animation changes */
	FDelegateHandle OnObjectPropertyChangedHandle;
#endif

	/** Preview LOD used in the simulation viewport */
	int32 CurrentPreviewLOD = INDEX_NONE;

	/** Boolean to check if we are recording the cache or not */
	bool bIsRecordingCache = false;

	/** Boolean to check if the simulation is locked onto the timeline */
	bool bIsSimulationLocked = false;

	/** What the viewport is currently displaying, set by the last user action (live sim / scrub / record). */
	EDataflowPreviewMode PreviewMode = EDataflowPreviewMode::Animation;

	/** True when the cache collection has recorded frames available for playback. */
	bool HasRecordedCache() const;
};




#undef UE_API
