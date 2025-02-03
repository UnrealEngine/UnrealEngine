// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

#include "Graph/MovieGraphDataTypes.h"
#include "Graph/MovieGraphQuickRenderSettings.h"
#include "LevelSequence.h"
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
	/* Begins a quick render using the provided settings. */
	static void BeginQuickRender(const UMovieGraphQuickRenderSettings& InQuickRenderSettings);

private:
	/**
	 * Gets the graph that should be used for the quick render. This will be a duplicate of either the user-specified graph or the default quick render graph.
	 * OutOriginalToDupeMap will provide a mapping of the pre-duplicate -> duplicate graphs (may contain multiple graphs if subgraphs are involved).
	 */
	static UMovieGraphConfig* GetQuickRenderGraph(UMovieGraphConfig* InUserSpecifiedGraph, TMap<TObjectPtr<UMovieGraphConfig>, TObjectPtr<UMovieGraphConfig>>& OutOriginalToDupeMap);

	/** Applies all necessary updates to the duplicated graph to prepare it for a quick render (adjusting start/end frames, etc). */
	static void ApplyQuickRenderUpdatesToDuplicateGraph(const UMovieGraphQuickRenderSettings& InQuickRenderSettings, UWorld* InEditorWorld, UMoviePipelineExecutorJob* InJob);

	/** Helper for ApplyQuickRenderUpdatesToDuplicateGraph() that applies actor editor visibility (by injecting a visibility modifier into the graph). */
	static void ApplyQuickRenderUpdatesToDuplicateGraph_ApplyEditorVisibility(const UWorld* InEditorWorld);

	/** Helper for ApplyQuickRenderUpdatesToDuplicateGraph() that applies viewport OCIO (by injecting overrides to file output and renderer nodes into the graph). */
	static void ApplyQuickRenderUpdatesToDuplicateGraph_ApplyOcio(UMoviePipelineExecutorJob* InJob, const FOpenColorIODisplayConfiguration* InOcioConfiguration);

	/** Injects a new node in the furthest-downstream position within the specified branch in the duplicated graph. */
	static UMovieGraphNode* InjectNodeIntoBranch(const TSubclassOf<UMovieGraphNode> NodeType, const FName& InBranchName);

	/**
	 * Populates TemporaryLevelSequence with the current level sequence, or sets up a new level sequence for rendering (depending on the mode that
	 * Quick Render is using).
	 */
	static void SetUpLevelSequenceForRender(const UMovieGraphQuickRenderSettings& InQuickRenderSettings);

	/** Gets the first world found of the specified type. */
	static UWorld* GetWorldOfType(EWorldType::Type WorldType);

	/** Does any setup needed in the PIE world prior to the render starting. */
	static void PerformPreRenderSetup(const UMovieGraphQuickRenderSettings& InQuickRenderSettings);

private:
	/** The temporary queue that is used by quick render. */
	inline static TStrongObjectPtr<UMoviePipelineQueue> TemporaryQueue = nullptr;

	/** The temporary graph that is used by quick render. Usually a duplicate of a graph created outside of quick render, but will be modified by quick render. */
	inline static TStrongObjectPtr<UMovieGraphConfig> TemporaryGraph = nullptr;

	/** The level sequence that is being used by Quick Render. In some cases this may be made specifically for a quick render, in other cases it may be a level sequence that existed before. */
	inline static TStrongObjectPtr<ULevelSequence> TemporaryLevelSequence = nullptr;

	/** Level sequence actors which had their AutoPlay settings turned off prior to render, and need to be turned back on again after the render finishes. */
	inline static TArray<TWeakObjectPtr<class ALevelSequenceActor>> ModifiedLevelSequenceActors;
};
