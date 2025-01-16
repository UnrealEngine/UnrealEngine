// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

#include "Graph/MovieGraphDataTypes.h"
#include "Graph/MovieGraphQuickRenderSettings.h"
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
	static void BeginQuickRender(const FMovieGraphQuickRenderSettings& InQuickRenderSettings);

	// TODO: Add python-exposed helper to refresh the variable assignments on the context?

private:
	/**
	 * Gets the graph that should be used for the quick render. This will be a duplicate of either the user-specified graph or the default quick render graph.
	 * OutOriginalToDupeMap will provide a mapping of the pre-duplicate -> duplicate graphs (may contain multiple graphs if subgraphs are involved).
	 */
	static UMovieGraphConfig* GetQuickRenderGraph(UMovieGraphConfig* InUserSpecifiedGraph, TMap<TObjectPtr<UMovieGraphConfig>, TObjectPtr<UMovieGraphConfig>>& OutOriginalToDupeMap);

	/** Applies all necessary updates to the duplicated graph to prepare it for a quick render (adjusting start/end frames, etc). */
	static void ApplyQuickRenderUpdatesToDuplicateGraph(const FMovieGraphQuickRenderSettings& InQuickRenderSettings, UWorld* InEditorWorld);

	/** Injects a new node in the furthest-downstream position within the Globals branch in the duplicated graph. */
	static UMovieGraphNode* InjectNodeIntoGlobals(const TSubclassOf<UMovieGraphNode> NodeType);

private:
	/** The temporary queue that is used by quick render. */
	inline static TStrongObjectPtr<UMoviePipelineQueue> TemporaryQueue = nullptr;

	/** The temporary graph that is used by quick render. Usually a duplicate of a graph created outside of quick render, but will be modified by quick render. */
	inline static TStrongObjectPtr<UMovieGraphConfig> TemporaryGraph = nullptr;
};
