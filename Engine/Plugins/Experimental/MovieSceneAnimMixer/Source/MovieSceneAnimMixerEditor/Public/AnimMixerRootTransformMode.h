// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class UMovieSceneRootMotionSettingsDecoration;
enum class EMovieSceneRootMotionTransformMode : uint8;

namespace UE::Sequencer::AnimMixerRootMotion
{
	// Set the decoration's Root Transform Mode and mark its channel proxy for rebuilding, since the mode decides which
	// channels the decoration shows. The caller owns the transaction and notifies Sequencer of the structure change.
	MOVIESCENEANIMMIXEREDITOR_API void SetRootTransformMode(UMovieSceneRootMotionSettingsDecoration& Decoration, EMovieSceneRootMotionTransformMode Mode);
}
