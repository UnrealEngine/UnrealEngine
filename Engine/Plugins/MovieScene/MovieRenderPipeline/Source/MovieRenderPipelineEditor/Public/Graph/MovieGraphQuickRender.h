// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

#include "Graph/MovieGraphQuickRenderSettings.h"
#include "LevelSequence.h"
#include "MoviePipelinePIEExecutor.h"
#include "MoviePipelineQueue.h"

class FEditorViewportClient;

/**
 * Provides the ability to perform a "Quick Render". A Quick Render is a render which requires no conventional Movie Render Queue setup, like
 * creating a queue, adding a job(s) to it, specifying the level sequence to use, providing a custom configuration or graph, etc. Quick Renders are
 * designed to get you a render as fast as possible while providing minimal configuration input, for use in things like approving animation.
 */
class MOVIERENDERPIPELINEEDITOR_API FMovieGraphQuickRender
{
public:
	/* Begins a quick render using the provided mode and settings. */
	static void BeginQuickRender(const EMovieGraphQuickRenderMode QuickRenderMode, const UMovieGraphQuickRenderModeSettings& InQuickRenderSettings);

private:
	/** Data that was cached prior to PIE starting. */
	struct FCachedPrePieData
	{
		/**
		 * Level sequence actors which had their AutoPlay setting turned ON prior to PIE (this setting needs to be turned OFF during PIE). This
		 * setting will be restored to ON after PIE ends.
		 */
		TArray<TWeakObjectPtr<class ALevelSequenceActor>> ModifiedLevelSequenceActors;
		
		/** The cameras that were selected. When PIE starts, the Outliner selection is cleared out, so it needs to be cached prior to PIE. */
		TArray<TWeakObjectPtr<ACameraActor>> SelectedCameras;
	};
	
	/**
	 * Gets the graph that should be used for the quick render. This will be a duplicate of either the user-specified graph or the default quick render graph.
	 * OutOriginalToDupeMap will provide a mapping of the pre-duplicate -> duplicate graphs (may contain multiple graphs if subgraphs are involved).
	 */
	static UMovieGraphConfig* GetQuickRenderGraph(UMovieGraphConfig* InUserSpecifiedGraph, TMap<TObjectPtr<UMovieGraphConfig>, TObjectPtr<UMovieGraphConfig>>& OutOriginalToDupeMap);

	/** Applies all necessary updates to the duplicated graph to prepare it for a quick render (adjusting start/end frames, etc). */
	static void ApplyQuickRenderUpdatesToDuplicateGraph(const UMovieGraphQuickRenderModeSettings& InQuickRenderSettings, UWorld* InEditorWorld, UMoviePipelineExecutorJob* InJob);

	/** Helper for ApplyQuickRenderUpdatesToDuplicateGraph() that applies actor editor visibility (by injecting a visibility modifier into the graph). */
	static void ApplyQuickRenderUpdatesToDuplicateGraph_ApplyEditorVisibility(const UWorld* InEditorWorld);

	/** Helper for ApplyQuickRenderUpdatesToDuplicateGraph() that applies viewport OCIO (by injecting overrides to file output and renderer nodes into the graph). */
	static void ApplyQuickRenderUpdatesToDuplicateGraph_ApplyOcio(const FOpenColorIODisplayConfiguration* InOcioConfiguration);

	/** Helper for ApplyQuickRenderUpdatesToDuplicateGraph() that applies viewport scalability if the graph didn't specify an explicit scalability setting. */
	static void ApplyQuickRenderUpdatesToDuplicateGraph_Scalability();

	/** Injects a new node in the furthest-downstream position within the specified branch in the duplicated graph. */
	static UMovieGraphNode* InjectNodeIntoBranch(const TSubclassOf<UMovieGraphNode> NodeType, const FName& InBranchName);

	/** Determines if the prerequisites for the given mode are met. */
	static bool AreModePrerequisitesMet(const EMovieGraphQuickRenderMode QuickRenderMode);

	/** Caches any necessary data before PIE starts. Stored in the CachedPrePieData member variable. */
	static void CachePrePieData(UWorld* InEditorWorld);

	/** Handles restoring data after PIE ends. */
	static void RestorePreRenderState(const EMovieGraphQuickRenderMode QuickRenderMode);

	/**
	 * Populates RenderingLevelSequence with the current level sequence, or sets up a new level sequence for rendering (depending on the mode that
	 * Quick Render is using).
	 */
	static void SetUpRenderingLevelSequence(const EMovieGraphQuickRenderMode QuickRenderMode);

	/**
	 * Populates UtilityLevelSequence with a level sequence used for utility purposes (like overriding the camera in use, or changing level
	 * visibility). It will be injected into the rendering level sequence as a subsequence.
	 */
	static void SetUpUtilityLevelSequence();

	/** Gets the first world found of the specified type. */
	static UWorld* GetWorldOfType(EWorldType::Type WorldType);

	/**
	 * Gets the explicitly-set playback range of the level sequence being rendered (set either by a selection in Sequencer, or custom start/end
	 * frames). If using the unaltered playback range of the level sequence, this will return an empty range.
	 */
	static TRange<FFrameNumber> GetPlaybackRange(const UMovieGraphQuickRenderModeSettings& InQuickRenderSettings);

	/** Does any setup needed in the PIE world prior to the render starting. */
	static void PerformPreRenderSetup(const EMovieGraphQuickRenderMode QuickRenderMode, UWorld* InEditorWorld, const UMovieGraphQuickRenderModeSettings& InQuickRenderSettings);

private:
	/** The temporary queue that is used by quick render. */
	inline static TStrongObjectPtr<UMoviePipelineQueue> TemporaryQueue = nullptr;

	/** The temporary executor that drives the quick render. */
	inline static TStrongObjectPtr<UMoviePipelinePIEExecutor> TemporaryExecutor = nullptr;

	/** The temporary graph that is used by quick render. Usually a duplicate of a graph created outside of quick render, but will be modified by quick render. */
	inline static TStrongObjectPtr<UMovieGraphConfig> TemporaryGraph = nullptr;

	/** The temporary evaluated graph that is generated before a render starts; some setup processes need to inspect it. */
	inline static TStrongObjectPtr<UMovieGraphEvaluatedConfig> TemporaryEvaluatedGraph = nullptr;

	/**
	 * The level sequence that is used for rendering (ie, provided directly to MRG to render from). Sometimes this will be the current level sequence
	 * in Sequencer, and other times it may be a temporary level sequence solely for use in Quick Render. It depends on the mode that is being used.
	 */
	inline static TStrongObjectPtr<ULevelSequence> RenderingLevelSequence = nullptr;
	
	/**
     * The level sequence that is being used by Quick Render for utility purposes. This is not directly rendered from, but may be included in another
     * level sequence to manipulate it (for example). For most modes, this will remain unused.
     */
    inline static TStrongObjectPtr<ULevelSequence> UtilityLevelSequence = nullptr;

	/** Any data that needed to be cached prior to starting PIE. */
	inline static FCachedPrePieData CachedPrePieData;
};
