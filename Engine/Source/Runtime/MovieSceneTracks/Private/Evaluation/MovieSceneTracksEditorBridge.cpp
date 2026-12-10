// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
