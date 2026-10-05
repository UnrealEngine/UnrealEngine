// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Graph/IMovieGraphEditorBridge.h"

/** Gives UMovieGraphConfig access to its editor representation (UMoviePipelineEdGraph). Registered by the editor module. */
class FMovieGraphEditorBridge : public IMovieGraphEditorBridge
{
public:
	//~ Begin IMovieGraphEditorBridge interface
	virtual TArray<FMovieGraphCommentBox> GetCommentBoxes(const UMovieGraphConfig* InGraph) const override;
	virtual FMovieGraphCommentBox AddCommentBox(UMovieGraphConfig* InGraph, const FMovieGraphCommentBox& InCommentBox) override;
	virtual bool UpdateCommentBox(UMovieGraphConfig* InGraph, const FMovieGraphCommentBox& InCommentBox) override;
	virtual bool RemoveCommentBox(UMovieGraphConfig* InGraph, const FGuid& InCommentBoxId) override;
	virtual bool IsGraphWritable(const UMovieGraphConfig* InGraph) const override;
	//~ End IMovieGraphEditorBridge interface
};
