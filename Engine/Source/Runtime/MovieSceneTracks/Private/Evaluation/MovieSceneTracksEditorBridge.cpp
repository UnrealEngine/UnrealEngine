// Copyright Epic Games, Inc. All Rights Reserved.

#include "Evaluation/MovieSceneTracksEditorBridge.h"

#if WITH_EDITOR

namespace UE::MovieScene
{

static IMovieSceneTracksEditorBridge* GMovieSceneTracksEditorBridge = nullptr;

void SetMovieSceneTracksEditorBridge(IMovieSceneTracksEditorBridge* InBridge)
{
	GMovieSceneTracksEditorBridge = InBridge;
}

IMovieSceneTracksEditorBridge* GetMovieSceneTracksEditorBridge()
{
	return GMovieSceneTracksEditorBridge;
}

}  // namespace UE::MovieScene

#endif  // WITH_EDITOR
