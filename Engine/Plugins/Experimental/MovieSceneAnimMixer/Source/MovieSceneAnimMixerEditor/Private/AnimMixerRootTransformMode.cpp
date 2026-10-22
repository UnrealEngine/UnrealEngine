// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimMixerRootTransformMode.h"

#include "MovieSceneAnimationMixerTrack.h"
#include "Systems/MovieSceneRootMotionSystem.h"

namespace UE::Sequencer::AnimMixerRootMotion
{
	void SetRootTransformMode(UMovieSceneRootMotionSettingsDecoration& Decoration, EMovieSceneRootMotionTransformMode Mode)
	{
		// Invalidated before Modify() so listeners see the dirty flag.
		Decoration.InvalidateDecorationChannelProxy();
		Decoration.Modify();
		Decoration.TransformMode.SetDefault((uint8)Mode);
	}
}
