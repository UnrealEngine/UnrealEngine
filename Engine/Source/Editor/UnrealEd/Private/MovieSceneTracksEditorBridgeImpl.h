// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

namespace UE::MovieScene
{

/** Registers UnrealEd's implementation of the MovieSceneTracks editor bridge. Called at editor engine init. */
void RegisterMovieSceneTracksEditorBridge();

/** Clears the MovieSceneTracks editor bridge. Called at editor engine shutdown. */
void UnregisterMovieSceneTracksEditorBridge();

}  // namespace UE::MovieScene
