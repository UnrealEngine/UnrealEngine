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
	CurrentSequence,
	CurrentShotAtPlayhead,
	CurrentViewport,
	SelectedCameras,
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
};
ENUM_CLASS_FLAGS(EMovieGraphQuickRenderViewportLookFlags)

/** Data that sets up user-configurable aspects of a quick render. */
USTRUCT(BlueprintType)
struct MOVIERENDERPIPELINECORE_API FMovieGraphQuickRenderSettings
{
	GENERATED_BODY()

	/** How to determine what the start/end frame should be. */
	UPROPERTY(Config)
	EMovieGraphQuickRenderFrameRangeType FrameRangeType = EMovieGraphQuickRenderFrameRangeType::PlaybackRange;

	/** The frame in the level sequence that the render will begin on. */
	UPROPERTY(Config)
	int32 CustomStartFrame = 0;

	/** The frame in the level sequence that the render will end on. */
	UPROPERTY(Config)
	int32 CustomEndFrame = 0;

	/** The properties of the viewport that should be applied to the quick render. These will override any equivalent properties specified in the graph. */
	UPROPERTY(Config)
	EMovieGraphQuickRenderViewportLookFlags ViewportLookFlags = EMovieGraphQuickRenderViewportLookFlags::None;

	// TODO: This should probably be deleted, since it will be controlled by variable assignments
	/** The directory that render outputs are saved to. */
	UPROPERTY(Config)
	FDirectoryPath OutputDirectory;

	/** The graph preset that is used to configure the render. If not specified, the quick render default graph will be used. */
	UPROPERTY(Config)
	TSoftObjectPtr<UMovieGraphConfig> GraphPreset = nullptr;

	/** What mode the quick render mode button is using. */
	UPROPERTY(Config)
	EMovieGraphQuickRenderButtonMode QuickAccessButtonMode = EMovieGraphQuickRenderButtonMode::NormalMovieRenderQueue;

	/** The mode that Quick Render will use when a render begins. Generally dictates the level sequence and camera(s) that will be used. */
	UPROPERTY(Config)
	EMovieGraphQuickRenderMode QuickRenderMode = EMovieGraphQuickRenderMode::CurrentSequence;

	/** Whether the settings dialog should be shown before a quick render is started. */
	UPROPERTY(Config)
	bool bShowSettingsBeforeQuickRender = false;

	/** The action that quick render should perform after a render is finished. */
	UPROPERTY(Config)
	EMovieGraphQuickRenderPostRenderActionType PostRenderBehavior = EMovieGraphQuickRenderPostRenderActionType::DoNothing;

	/** Values that are set on the variables contained within the graph preset. */
	// TODO: This can't be stored as config... how to fix this?
	UPROPERTY()
	TArray<TObjectPtr<UMovieJobVariableAssignmentContainer>> GraphVariableAssignments;

	// TODO: This should probably be deleted, since it will be controlled by variable assignments
	/** The resolution to render at. */
	UPROPERTY(Config)
	FMovieGraphNamedResolution Resolution = FMovieGraphNamedResolution(FName(), FIntPoint(-1, -1), FString());
};