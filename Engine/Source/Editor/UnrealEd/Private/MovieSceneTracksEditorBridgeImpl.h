// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::MovieScene
{

/** Registers UnrealEd's implementation of the MovieSceneTracks editor bridge. Called at editor engine init. */
void RegisterMovieSceneTracksEditorBridge();

/** Clears the MovieSceneTracks editor bridge. Called at editor engine shutdown. */
void UnregisterMovieSceneTracksEditorBridge();

}  // namespace UE::MovieScene
