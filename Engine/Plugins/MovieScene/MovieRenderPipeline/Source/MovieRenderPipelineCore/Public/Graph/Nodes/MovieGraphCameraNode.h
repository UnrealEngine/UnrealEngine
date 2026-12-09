// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Graph/MovieGraphNode.h"
#include "MovieRenderPipelineDataTypes.h" // For EMoviePipelineShutterTiming
#include "MovieGraphCameraNode.generated.h"

#define UE_API MOVIERENDERPIPELINECORE_API

class UCameraComponent;
class UMovieGraphCollection;
class UMovieGraphEvaluatedConfig;
class UWorld;

/** Determines which cameras the Camera Settings node renders. */
UENUM(BlueprintType)
enum class EMovieGraphRenderCameraMethod : uint8
{
	/** Renders the camera from the Camera Cut Track. */
	Default,

	/**
	 * Renders every camera in the Level Sequence that is adjacent to the Camera Cut Track (the sequence's sidecar cameras), with an additional
	 * render for each renderer for each camera.
	 */
	AllCameras UMETA(DisplayName = "All Cameras"),

	/**
	 * Renders the cameras in the world (eg, cameras placed in the level, or cameras that the Level Sequence spawns) that are in any of the
	 * enabled collections chosen on the Camera Settings node, with an additional render for each renderer for each camera.
	 */
	Collection
};

/** A node which configures global camera settings that are shared among all renders. */
UCLASS(MinimalAPI)
class UMovieGraphCameraSettingNode : public UMovieGraphSettingNode
{
	GENERATED_BODY()

public:
	UE_API UMovieGraphCameraSettingNode();

	virtual EMovieGraphBranchRestriction GetBranchRestriction() const override { return EMovieGraphBranchRestriction::Globals; }
	UE_API virtual void GetFormatResolveArgs(FMovieGraphResolveArgs& OutMergedFormatArgs, const FMovieGraphRenderDataIdentifier& InRenderDataIdentifier) const override;
	UE_API virtual void PrepareForEvaluation() override;
	UE_API virtual void PostFlatten() override;

	//~ Begin UObject interface
	UE_API virtual void PostLoad() override;
	UE_API virtual void PostEditImport() override;
	//~ End UObject interface

	/**
	 * Returns true if the sequence's sidecar cameras are rendered instead of the Camera Cut camera (ie, Render Camera Method is All Cameras).
	 * With a Render Camera Method of Collection, the renderer renders the cameras that the collections match instead.
	 */
	UE_API bool UsesSidecarCameras() const;

	/**
	 * Returns true if this node's collections are used: the node overrides Render Camera Method to Collection, or gets Render Camera Method
	 * from a connected pin (see UMovieGraphPin::HasEnabledValueConnection()). Otherwise the node's collections are ignored (and don't replace the collections of upstream nodes).
	 */
	UE_API bool UsesOwnRenderCameraCollections() const;

	/** Gets the names of the collections whose cameras are rendered when Render Camera Method is Collection. */
	UFUNCTION(meta = (PythonCallable), Category = "Camera")
	UE_API TArray<FName> GetRenderCameraCollections() const;

	/**
	 * Adds a collection whose cameras are rendered when Render Camera Method is Collection. Collections are found by name in the evaluated graph
	 * when the render starts. Adding a collection that is already on the node does nothing.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Camera")
	UE_API void AddRenderCameraCollection(const FName& InCollectionName);

	/** Removes a collection. Returns true if the collection was found and removed, else false. */
	UFUNCTION(meta = (PythonCallable), Category = "Camera")
	UE_API bool RemoveRenderCameraCollection(const FName& InCollectionName);

	/**
	 * Gets whether the collection with the given name is enabled. The cameras in a disabled collection aren't rendered, but the collection stays
	 * on the node. Collections are enabled when they're added.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Camera")
	UE_API bool IsRenderCameraCollectionEnabled(const FName& InCollectionName) const;

	/** Enables or disables a collection on the node. Does nothing if the collection isn't on the node. */
	UFUNCTION(meta = (PythonCallable), Category = "Camera")
	UE_API void SetRenderCameraCollectionEnabled(const FName& InCollectionName, const bool bIsEnabled);

	/** Gets the names of the enabled collections, in the order that they were added. */
	UE_API TArray<FName> GetEnabledRenderCameraCollections() const;

	/**
	 * Finds the enabled collections named by this node in InEvaluatedConfig. Collection nodes on the Globals branch are used first; a collection
	 * that isn't on the Globals branch is taken from the first other branch that has it. The names of enabled collections that can't be found are
	 * added to OutMissingCollectionNames, if provided. Disabled collections are ignored.
	 */
	UE_API TArray<const UMovieGraphCollection*> FindRenderCameraCollections(const UMovieGraphEvaluatedConfig* InEvaluatedConfig, TArray<FName>* OutMissingCollectionNames = nullptr) const;

	/**
	 * Gets the cameras matched by any of InCollections when they are evaluated in InWorld, sorted by name. A matched camera component is used
	 * directly; a matched actor provides the camera component that Camera Cuts use (its active one, or else its first one), and is skipped if
	 * it has none. Cameras whose actor is hidden (or is a child actor of a hidden actor) are skipped, and logged. OutCameraNames gets a unique
	 * name for each camera (in the same order), which is its actor's label, followed by the component's name if more than one of the actor's
	 * cameras is matched.
	 */
	static UE_API void GetCamerasInCollections(const TArray<const UMovieGraphCollection*>& InCollections, const UWorld* InWorld, TArray<UCameraComponent*>& OutCameras, TArray<FString>& OutCameraNames);

#if WITH_EDITOR
	UE_API virtual FText GetNodeTitle(const bool bGetDescriptive = false) const override;
	UE_API virtual FText GetMenuCategory() const override;
	UE_API virtual FLinearColor GetNodeTitleColor() const override;
	UE_API virtual FSlateIcon GetIconAndTint(FLinearColor& OutColor) const override;
#endif

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Overrides, meta = (InlineEditConditionToggle))
	uint8 bOverride_ShutterTiming : 1;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Overrides, meta = (InlineEditConditionToggle))
	uint8 bOverride_OverscanPercentage : 1;


	UE_DEPRECATED(6.0, "Use bOverride_RenderCameraMethod instead.")
	UPROPERTY(BlueprintReadWrite, Category = Overrides, meta = (DeprecatedProperty, DeprecationMessage = "Use bOverride_RenderCameraMethod instead."))
	uint8 bOverride_bRenderAllCameras : 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Overrides, meta = (InlineEditConditionToggle))
	uint8 bOverride_RenderCameraMethod : 1;

	/*
	* Determines which cameras are rendered.
	*
	* Default renders the camera from the Camera Cut Track.
	*
	* All Cameras examines your Level Sequence for additional cameras and creates an additional render for each renderer for each camera. The
	* Camera Cut Track/Section is still used to determine the range of time to render, and then all Camera Actors that are in the level sequence
	* adjacent to the Camera Cut Track will be considered for rendering. They are expected to exist the entire time and do not support rendering
	* sub-ranges. This increases render duration (100% per camera) and has increased VRAM/RAM requirements. However all cameras are rendered on
	* the same engine tick so they should all see a consistent view of the world which can be useful for things like particle effects, etc.
	*
	* Collection renders the cameras in the world that are in at least one of the enabled collections chosen on this node, with an additional
	* render for each renderer for each camera. These can be any cameras: cameras placed in the level, or cameras that the Level Sequence binds or
	* spawns. A camera is in a collection if its camera actor, or its camera component, is matched. Cameras whose actor is hidden are not rendered. The Camera Cut camera is only rendered if a
	* collection matches it. The Camera Cut Track/Section is still used to determine the range of time to render. Cameras are matched when each
	* shot is set up, so cameras that don't exist yet at that point (eg, Spawnable cameras that haven't spawned) are not rendered, and a matched
	* camera must exist for the whole shot. The render is aborted if an enabled collection can't be found in the graph, if no collections are
	* enabled, or if a shot has no cameras in the enabled collections.
	*
	* With All Cameras and Collection, the player camera manager's post-processing and camera shakes are not applied.
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (EditCondition = "bOverride_RenderCameraMethod"))
	EMovieGraphRenderCameraMethod RenderCameraMethod;

	/**
	* Shutter Timing allows you to bias the timing of your shutter angle to either be before, during, or after
	* a frame. When set to FrameClose, it means that the motion gathered up to produce frame N comes from 
	* before and right up to frame N. When set to FrameCenter, the motion represents half the time before the
	* frame and half the time after the frame. When set to FrameOpen, the motion represents the time from 
	* Frame N onwards.
	* 
	* As an example, here are 4 temporal subsamples with 180 degree shutter angle (50% motion blur) between frames A & B:
	*
	* FrameClose
	* F-------F-------F
	* ----1234---------
	* ----AAAA---------
	*
	* FrameCenter
	* F-------F-------F
	* ------1234-------
	* ------AABB-------
	*
	* FrameOpen
	* F-------F-------F
	* --------1234-----
	* --------BBBB-----
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (EditCondition = "bOverride_ShutterTiming"))
	EMoviePipelineShutterTiming ShutterTiming;

	/**
	* Overscan percent enables rendering additional pixels beyond the current target resolution, and can be used in conjunction 
	* with the EXR output format to add post-processing effects such as lens distortion. Please note that using this feature may cause
	* the render to appear different in some scenarios (for example, auto-exposure may be impacted due to the increased FoV picking
	* up additional lighting).
	* 
	* With EXR outputs, the non-overscanned pixel data is contained in the EXR "display window", and the overscanned pixel data is
	* contained in the "data window". For example, a 1920x1080 render with 10% overscan will result in a 2112x1188 render; the display
	* window will be 1920x1080, and the data window will be 2112x1188. For all other formats, the pixels are cropped to the
	* original target resolution (ie, no extra pixel data is included).
	*
	* Note: This uses values in the [0-100] range, and not [0-1] like the preset system, to bring it in-line with other usages
	* of overscan in the engine (like nDisplay).
	*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta = (DisplayName = "Overscan Percentage Override", UIMin = "0", UIMax = "100", ClampMin = "0", ClampMax = "100"), Category = "Settings", meta = (EditCondition = "bOverride_OverscanPercentage"))
	float OverscanPercentage;

	/**
	* Deprecated: use Render Camera Method instead (true is All Cameras, false is Default). When the node is loaded or pasted, a value here is
	* moved to Render Camera Method and this is cleared. A value here never replaces a Render Camera Method of Collection.
	*
	* A value that is set on a node that is already loaded (eg, by a script) is ignored: it is cleared, with a warning, the next time the
	* graph is evaluated.
	*
	* A connected Render All Cameras pin still works, with its node's priority: its value is used unless a downstream node chooses a Render
	* Camera Method (with an override, or a connected pin). As above, it never replaces a Collection from any node.
	*/
	UE_DEPRECATED(6.0, "Use RenderCameraMethod instead. This is false after the node is loaded, because its value is moved to RenderCameraMethod.")
	UPROPERTY(BlueprintReadWrite, Category = "Settings", meta = (HideInActiveRenderSettings, DeprecatedProperty, DeprecationMessage = "Use RenderCameraMethod instead. This is false after the node is loaded, because its value is moved to RenderCameraMethod."))
	bool bRenderAllCameras;

private:
	/**
	 * Moves the deprecated Render All Cameras override and value to Render Camera Method, then clears them. Returns true if anything was moved.
	 * Never replaces a Render Camera Method of Collection.
	 */
	bool MigrateDeprecatedRenderAllCameras();

	/**
	 * Clears (with a warning) a deprecated Render All Cameras override and value that were set after the node was loaded, unless the
	 * deprecated pin is connected. They aren't applied to Render Camera Method.
	 */
	void DiscardDeprecatedRenderAllCamerasFromScript();

	/** Clears the deprecated Render All Cameras override and value. */
	void ClearDeprecatedRenderAllCameras();

	/** Returns true if the deprecated Render All Cameras pin is exposed and can provide a value (see UMovieGraphPin::HasEnabledValueConnection()). */
	bool CanDeprecatedRenderAllCamerasPinProvideValue() const;

	/**
	 * Removes the deprecated Render All Cameras pin if it was exposed and isn't connected. A connected pin is kept, since flattening still
	 * resolves its value (which PostFlatten() then moves to Render Camera Method), and a warning is logged.
	 */
	void MigrateDeprecatedRenderAllCamerasPin();

	/**
	 * Set before the node is merged (in PrepareForEvaluation) if the node chooses the cameras to render: it overrides Render Camera Method, or
	 * its Render Camera Method pin or its deprecated Render All Cameras pin is connected. The merge then takes
	 * bUsesDeprecatedRenderAllCamerasPin from the most downstream node that does.
	 */
	UPROPERTY(Transient)
	uint8 bOverride_bUsesDeprecatedRenderAllCamerasPin : 1;

	/**
	 * Set before the node is merged (in PrepareForEvaluation) if the node chooses the cameras to render with its connected deprecated Render
	 * All Cameras pin. On the flattened node, PostFlatten() only applies the deprecated pin's value if this is set.
	 */
	UPROPERTY(Transient, meta = (HideInActiveRenderSettings))
	bool bUsesDeprecatedRenderAllCamerasPin = false;

	/**
	 * Set before the node is merged (in PrepareForEvaluation) if UsesOwnRenderCameraCollections() and RenderCameraCollections isn't empty, so
	 * that a node without collections, or whose collections aren't used, doesn't replace upstream collections.
	 */
	UPROPERTY()
	uint8 bOverride_RenderCameraCollections : 1;

	/**
	 * Set with bOverride_RenderCameraCollections, so that the disabled collections always come from the same node as the collections they
	 * disable.
	 */
	UPROPERTY()
	uint8 bOverride_DisabledRenderCameraCollections : 1;

	/** The names of the collections whose cameras are rendered when Render Camera Method is Collection. Edited in the details panel's Collections section. */
	UPROPERTY()
	TArray<FName> RenderCameraCollections;

	/** The collections in RenderCameraCollections that are disabled. Edited with the checkboxes in the details panel's Collections section. */
	UPROPERTY()
	TSet<FName> DisabledRenderCameraCollections;
};

#undef UE_API
