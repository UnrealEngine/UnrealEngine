// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UMovieGraphConfig;
class UMoviePipelineBasicConfig;

namespace UE::MovieRenderPipelineEditor::Private
{
	/** Generates a graph from a Basic config, prompts for an asset location, saves it, and returns the saved graph asset. */
	bool SaveBasicConfigAsGraphConfig(UMoviePipelineBasicConfig* InBasicConfig, UMovieGraphConfig*& OutGraphConfig);
}
