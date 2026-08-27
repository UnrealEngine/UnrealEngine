// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/ToolsetDefinition.h"

#include "MovieRenderPipelineToolset.generated.h"

/** Native utilities for Movie Render Graph that are not available through the Unreal Python API. */
UCLASS(BlueprintType, Hidden)
class UMovieRenderPipelineToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Returns a complete snapshot of a Movie Render Graph, including nodes that are disconnected from the output.
	 *
	 * Each node includes its display name, unique object name, class, pins, and connected endpoints. Nodes that
	 * cannot be reached by traversing upstream from the output are marked [DISCONNECTED FROM OUTPUT].
	 *
	 * Use the object name from the snapshot with unreal.find_object(graph, object_name) when editing a node in
	 * Python. UMovieGraphConfig::GetNodes() is not reflected, so Python cannot otherwise enumerate disconnected
	 * nodes reliably.
	 *
	 * @param InConfigPath Content-browser path to a MovieGraphConfig asset, such as /Game/Rendering/MyGraph.
	 * @return A graph snapshot with node lines formatted as [Display Name] {ObjectName}.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "Movie Render Graph")
	static FString GetGraphTopology(const FString& InConfigPath);
};
