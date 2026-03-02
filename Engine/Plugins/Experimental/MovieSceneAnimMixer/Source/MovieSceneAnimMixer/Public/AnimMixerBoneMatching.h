// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/Set.h"
#include "Misc/FrameTime.h"
#include "EntitySystem/MovieSceneEntityIDs.h"
#include "EntitySystem/MovieSceneSequenceInstanceHandle.h"

class UMovieSceneEntitySystemLinker;
class UMovieSceneAnimationMixerTrack;
class UMovieSceneSection;

struct FMovieSceneBoneMatchData;

namespace UE::UAF { struct FKeyframeState; }

namespace UE::MovieScene::AnimMixerBoneMatching
{

struct FBoneMatchingContext
{
	UMovieSceneEntitySystemLinker* Linker = nullptr;
	FInstanceHandle InstanceHandle;
	UMovieSceneAnimationMixerTrack* MixerTrack = nullptr;

	// Sequencer playhead time, used when MatchTimeMode == AtCurrentTime
	FFrameTime CurrentTime;
};

// Compute the bone match transform for a target section.
// Evaluates the ECS at the resolved match time to get both the underlying
// pose (everything except the target, capped at the target's priority) and
// the target section's isolated pose, then computes the selective per-axis
// match offset between them.
//
// Returns a copy of Settings with MatchTransform, bIsValid, and bIsDirty updated.
MOVIESCENEANIMMIXER_API FMovieSceneBoneMatchData ComputeBoneMatch(
	UMovieSceneSection* TargetSection,
	const FMovieSceneBoneMatchData& Settings,
	const FBoneMatchingContext& Context);

// Extract a bone's component-space transform from a baked keyframe.
// Walks up the parent chain from the target bone to root, accumulating
// local transforms into component space. Returns identity if the bone
// is not found or the keyframe is null.
MOVIESCENEANIMMIXER_API FTransform ExtractBoneComponentSpaceTransform(
	const UE::UAF::FKeyframeState* Keyframe,
	FName BoneName);

// After a section's bone match is updated, propagate rematches to any
// sections whose ReferenceSection points to it. Recurses through the
// dependency chain using a visited set to prevent infinite loops.
MOVIESCENEANIMMIXER_API void PropagateRematch(
	UMovieSceneSection* UpdatedSection,
	const FBoneMatchingContext& Context,
	TSet<UMovieSceneSection*>& Visited);

} // namespace UE::MovieScene::AnimMixerBoneMatching
