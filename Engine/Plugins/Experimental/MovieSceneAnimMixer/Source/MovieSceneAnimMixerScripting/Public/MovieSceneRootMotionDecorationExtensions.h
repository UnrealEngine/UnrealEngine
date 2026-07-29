// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "MovieSceneBoneMatchData.h"

#include "MovieSceneRootMotionDecorationExtensions.generated.h"

class UMovieSceneRootMotionSettingsDecoration;
class UMovieSceneSection;

#define UE_API MOVIESCENEANIMMIXERSCRIPTING_API

/**
 * Function library for root-motion operations that require evaluating the
 * sequence in the editor (bone matching, re-centering). The mode/keep-state/
 * loop/space/source channel defaults and the Location/Rotation offset channels
 * are NOT here; they're reached generically through
 * UMovieSceneDecorationContainerExtensions::GetDecorationChannels.
 *
 * These helpers operate against the currently-active sequencer instance
 * (ULevelSequenceEditorBlueprintLibrary::GetCurrentSequencer).
 *
 * The section's owning sequence must be the one currently FOCUSED in Sequencer.
 * Sections inside a subsequence are supported, but drill into it first - the bake
 * uses the playhead, which is in the focused sequence's local space.
 *
 * Callers are responsible for passing a Settings decoration that actually belongs
 * to the Section they pass alongside it. That pairing is NOT validated: mismatching
 * them writes the result into the unrelated decoration and still reports success.
 *
 * All three functions return false on failure and log the reason. Treat false as
 * "check the log" rather than mapping it to a specific cause.
 */
UCLASS()
class UMovieSceneRootMotionDecorationExtensions : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:

	/**
	 * Configure and bake a bone match on the target section, as the right-click
	 * "Match Bone" dialog does. On success this sets TransformMode to BoneMatch on
	 * the Settings decoration passed in (not on TargetSection - see the note above
	 * about the pairing being the caller's responsibility) and propagates rematches
	 * to dependent bone-matched sections on the same mixer track.
	 *
	 * @param Settings         The Root Motion Settings decoration on TargetSection.
	 * @param TargetSection    The section whose root will be aligned.
	 * @param BoneName         Bone to align (e.g. "pelvis").
	 * @param ReferenceSection Reference section, required by the time modes that read it:
	 *                         AtStartOfReferenceSection, AtEndOfReferenceSection and
	 *                         InBetween (which uses the midpoint between the target's
	 *                         start and the reference's end). Ignored by AtCurrentTime,
	 *                         AtStartOfSelectedSection and AtEndOfSelectedSection.
	 *                         Python callers spell these AT_CURRENT_TIME,
	 *                         AT_START_OF_REFERENCE_SECTION, etc.
	 * @param TimeMode         When the match transform is evaluated.
	 * @param bMatchLocationX/Y/Z, bMatchRotationX/Y/Z
	 *                         Which axes participate. Defaults match the dialog
	 *                         (LocXY + RotZ: the typical "feet aligned, facing
	 *                         preserved" setup).
	 *
	 * @return true on success. false covers both bad arguments and a failed match -
	 *         there is no separate error out-param, so check the log for which.
	 */
	UFUNCTION(BlueprintCallable, Category = "Sequencer|AnimMixer|RootMotion")
	static UE_API bool SetBoneMatch(
		UMovieSceneRootMotionSettingsDecoration* Settings,
		UMovieSceneSection* TargetSection,
		FName BoneName,
		UMovieSceneSection* ReferenceSection,
		EBoneMatchTimeMode TimeMode,
		bool bMatchLocationX = true,
		bool bMatchLocationY = true,
		bool bMatchLocationZ = false,
		bool bMatchRotationX = false,
		bool bMatchRotationY = false,
		bool bMatchRotationZ = true);

	/**
	 * Clear the bone match on this decoration. If TransformMode was BoneMatch,
	 * reverts it to Asset.
	 *
	 * Dependent sections whose own match was computed relative to this one are
	 * rematched, the same way SetBoneMatch propagates - clearing a match that others
	 * derive from would otherwise leave them holding stale transforms.
	 *
	 * Clearing a decoration that has no prior match succeeds, but still pushes an undo
	 * entry and dirties the package - it is not a free no-op.
	 *
	 * @return true on success; false on failure, with the reason logged.
	 */
	UFUNCTION(BlueprintCallable, Category = "Sequencer|AnimMixer|RootMotion")
	static UE_API bool ClearBoneMatch(
		UMovieSceneRootMotionSettingsDecoration* Settings,
		UMovieSceneSection* Section);

	/**
	 * Bake the current playhead's root transform into Settings.RootOriginLocation,
	 * mirroring the right-click "Re-center Root Transform" menu. Lets the keyed
	 * offset rotate around the playhead pose rather than the asset's origin.
	 *
	 * Evaluates the section in isolation at the focused sequence's local playhead
	 * time with bSkipRootMotionConversion=true.
	 *
	 * @return true on success; false on failure, with the reason logged. The most common
	 *         failure is a bake that produced no usable pose; in that case the transaction
	 *         is cancelled and RootOriginLocation is left unchanged rather than being
	 *         overwritten with an identity-derived value.
	 */
	UFUNCTION(BlueprintCallable, Category = "Sequencer|AnimMixer|RootMotion")
	static UE_API bool RecenterRootTransform(
		UMovieSceneRootMotionSettingsDecoration* Settings,
		UMovieSceneSection* Section);
};

#undef UE_API
