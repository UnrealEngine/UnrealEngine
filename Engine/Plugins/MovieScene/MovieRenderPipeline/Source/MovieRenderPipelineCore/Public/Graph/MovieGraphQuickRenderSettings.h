// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "MovieGraphNamedResolution.h"

#include "MovieGraphQuickRenderSettings.generated.h"

class UMovieGraphConfig;
class UMovieJobVariableAssignmentContainer;

/** The type of render that the Quick Render toolbar button performs. */
UENUM(BlueprintType)
enum class EMovieGraphQuickRenderButtonMode : uint8
{
	/** Uses the active queue in the Movie Render Queue editor to do a render. */
	NormalMovieRenderQueue,

	/** Use the Quick Render configuration to do a render. */
	QuickRender
};

/** The available modes for Quick Render to be put into. */
UENUM(BlueprintType)
enum class EMovieGraphQuickRenderMode : uint8
{
	/** Renders the level sequence that is currently active in Sequencer. */
	CurrentSequence,

	/** Renders the shot that Sequencer's playhead is currently at. This mode is currently not implemented. */
	/* CurrentShotAtPlayhead, */

	/** Renders a single frame using the current viewport's camera. */
	CurrentViewport,

	/** Renders one frame for each camera actor selected in the Outliner. */
	SelectedCameras,

	/** Renders the level sequence active in Sequencer, but uses the viewport's camera instead (for the entire duration of the render). */
	UseViewportCameraInSequence
};

/** The frame range within the active level sequence that a Quick Render should use. */
UENUM(BlueprintType)
enum class EMovieGraphQuickRenderFrameRangeType : uint8
{
	/** Use the frame range specified by the sequence's start and end frame. */
	PlaybackRange,

	/** Use the sequence's selection as the start and end frame. */
	SelectionRange,

	/** Use a custom frame range. */
	Custom
};

/** The action that quick render should take after finishing the render. */
UENUM(BlueprintType)
enum class EMovieGraphQuickRenderPostRenderActionType : uint8
{
	/** Do nothing after the render. */
	DoNothing,

	/** Open the movie that was generated from Quick Render. Opens via the operating system's default viewing application for the type of media that was created. */
	PlayRenderOutput
};

/** The aspects of the viewport that should be applied to the quick render. */
UENUM(BlueprintType, meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class EMovieGraphQuickRenderViewportLookFlags : uint8
{
	None		= 0	UMETA(Hidden),
	Ocio		= 1 << 0 UMETA(DisplayName = "OCIO"),
	ShowFlags	= 1 << 1,
	ViewMode	= 1 << 2,
	Visibility	= 1 << 3,
};
ENUM_CLASS_FLAGS(EMovieGraphQuickRenderViewportLookFlags)

/** TODO: Docs */
UENUM(BlueprintType)
enum class EMovieGraphQuickRenderSettingsCategory : uint8
{
	Camera,
	Sequence,
	Viewport
};

#if WITH_EDITOR
DECLARE_MULTICAST_DELEGATE(FOnMovieGraphQuickRenderGraphChanged);
#endif

/** Data that specifies user-configurable aspects of a quick render. */
UCLASS(BlueprintType)
class MOVIERENDERPIPELINECORE_API UMovieGraphQuickRenderSettings : public UObject
{
	GENERATED_BODY()

public:
	UMovieGraphQuickRenderSettings();
	
	/** Gets the Quick Render settings that have been persisted to disk (Saved/MovieRenderPipeline/QuickRenderSettings.uasset). */
	UFUNCTION(BlueprintCallable, Category="Quick Render")
	static UMovieGraphQuickRenderSettings* GetSavedQuickRenderSettings();

	/**
	 * Within the settings object provided, refreshes the variable assignments in the settings to match the setting's GraphPreset. Note that
	 * changing the graph preset within the editor will do this automatically, but if changing the graph outside of the editor, this may need to be
	 * run manually.
	 */
	UFUNCTION(BlueprintCallable, Category="Quick Render")
	static void RefreshVariableAssignments(UMovieGraphQuickRenderSettings* InSettings);

private:
	inline static const FString QuickRenderSettingsPackagePath = TEXT("/Temp/MovieRenderPipeline/QuickRenderSettings");
	inline static FDelegateHandle OnEnginePreExitHandle;

private:
#if WITH_EDITOR
	/** Saves the settings to a uasset file (Saved/MovieRenderPipeline/QuickRenderSettings.uasset). The file will be created if it doesn't exist. */
	static void SaveSettings(const UMovieGraphQuickRenderSettings* InSettings);
#endif

#if WITH_EDITOR
	//~ Begin UObject Interface
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~ End UObject Interface
#endif

public:
#if WITH_EDITOR
	FOnMovieGraphQuickRenderGraphChanged OnGraphChangedDelegate;
#endif
	
	/** The graph preset that is used to configure the render. If not specified, the quick render default graph will be used. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Configuration", DisplayName="Movie Render Graph Config")
	TSoftObjectPtr<UMovieGraphConfig> GraphPreset;

	/** The action that quick render should perform after a render is finished. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Configuration", DisplayName="After Render")
	EMovieGraphQuickRenderPostRenderActionType PostRenderBehavior = EMovieGraphQuickRenderPostRenderActionType::PlayRenderOutput;

	/** Enables/disables the ViewportLookFlags property from taking effect. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Quick Render", meta=(InlineEditConditionToggle))
	bool bOverride_ViewportLookFlags = false;

	// Note: ViewportLookFlags is an int32 instead of the enum to satisfy the requirement of the Bitmask/BitmaskEnum metadata; this can be changed back to the enum once
	// a proper customization per the design is done.
	
	/** The properties of the viewport that should be applied to the quick render. These will override any equivalent properties specified in the graph. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Quick Render", DisplayName="Apply Viewport Look", meta=(EditCondition="bOverride_ViewportLookFlags", Bitmask, BitmaskEnum="/Script/MovieRenderPipelineCore.EMovieGraphQuickRenderViewportLookFlags"))
	int32 ViewportLookFlags = static_cast<int32>(EMovieGraphQuickRenderViewportLookFlags::None);

	/** How to determine what the start/end frame should be. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Quick Render", DisplayName="Sequencer Frame Range")
	EMovieGraphQuickRenderFrameRangeType FrameRangeType = EMovieGraphQuickRenderFrameRangeType::PlaybackRange;

	/** The frame in the level sequence that the render will begin on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Quick Render", meta=(EditCondition="FrameRangeType == EMovieGraphQuickRenderFrameRangeType::Custom", EditConditionHides))
	int32 CustomStartFrame = 0;

	/** The frame in the level sequence that the render will end on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Quick Render", meta=(EditCondition="FrameRangeType == EMovieGraphQuickRenderFrameRangeType::Custom", EditConditionHides))
	int32 CustomEndFrame = 0;

	/** Values that are set on the variables contained within the graph preset. See note on RefreshVariableAssignments(). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Primary Graph Variables")
	TArray<TObjectPtr<UMovieJobVariableAssignmentContainer>> GraphVariableAssignments;

	// 
	// ---- The settings below should generally not need to be controlled outside of the UI. ----
	//

	/** TODO: Docs */
	UPROPERTY()
	EMovieGraphQuickRenderSettingsCategory SettingsCategory;

	/** What mode the quick render mode button is using. */
	UPROPERTY()
	EMovieGraphQuickRenderButtonMode QuickAccessButtonMode = EMovieGraphQuickRenderButtonMode::NormalMovieRenderQueue;

	/** The mode that Quick Render will use when a render begins. Generally dictates the level sequence and camera(s) that will be used. */
	UPROPERTY()
	EMovieGraphQuickRenderMode QuickRenderMode = EMovieGraphQuickRenderMode::CurrentSequence;

	/** Whether the settings dialog should be shown before a quick render is started. */
	UPROPERTY()
	bool bShowSettingsBeforeQuickRender = false;
};