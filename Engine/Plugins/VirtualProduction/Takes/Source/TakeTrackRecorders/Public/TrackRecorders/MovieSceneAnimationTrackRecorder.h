// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IMovieSceneTrackRecorderFactory.h"
#include "Templates/SharedPointer.h"
#include "MovieScene.h"
#include "MovieSceneTrackRecorder.h"
#include "MovieSceneAnimationTrackRecorderSettings.h"
#include "Animation/AnimSequence.h"
#include "Serializers/MovieSceneAnimationSerialization.h"
#include "Sections/MovieSceneSkeletalAnimationSection.h"
#include "IAnimRecorderInstance.h"

#include "MovieSceneAnimationTrackRecorder.generated.h"

#define UE_API TAKETRACKRECORDERS_API

class FMovieScene3DTransformTrackRecorder;
class UMovieScene3DTransformTrack;
class UMovieSceneSkeletalAnimationTrack;
class USkeletalMesh;
class USkeleton;
class USkinnedAsset;
class UTakeRecorderActorSource;
struct FActorRecordingSettings;

/**
 * A finite-range skeletal animation recording, consisting of a MovieScene section, a Recorder instance,
 * and the AnimSequence that it produces.
 *
 * Usually, the track recorder will produce exactly one of these. However, if the recorded component's skeletal
 * mesh or skeleton changes, or its Recorder stops itself, another Section will be opened with a new Recorder and
 * produce a new AnimSequence.
 */
struct FSkeletalAnimationSectionRecording
{
	/** The MovieScene section for this section recording */
	TWeakObjectPtr<UMovieSceneSkeletalAnimationSection> Section;

	/** The AnimSequence for this section recording */
	TWeakObjectPtr<UAnimSequence> AnimSequence;

	/** The SkeletalMesh the component had when its recorder started. */
	TWeakObjectPtr<USkeletalMesh> SkeletalMesh;

	/**
	 * The skinned asset this section's bone tracks are laid out against: the leader pose component's asset where the
	 * component follows one, otherwise its own mesh. Captured with the section because the component can be replaced
	 * between sections.
	 */
	TWeakObjectPtr<USkinnedAsset> SkinnedAsset;

	/**
	 * Transform of the recorded component relative to its owning actor, captured from the component this section was
	 * recorded from. Kept per section because the component can be replaced between sections.
	 */
	FTransform ComponentTransform = FTransform::Identity;

	/** The Recorder instance for this section recording */
	TSharedPtr<UE::AnimationRecording::IAnimRecorderInstance> Recorder;

	/** Root transform at this section's first frame, captured when the section closes. */
	FTransform InitialRootTransform = FTransform::Identity;

	/**
	 * The end frame of this section recording, set when the section is closed.
	 * An unset value indicates that the section is still open (if bIsRecording is true) or failed to initialize (if bIsRecording is false).
	 */
	TOptional<FFrameNumber> ExclusiveEndFrame;

	/**
	 * True if this section's Recorder removed the root motion from its bones, leaving it to be moved onto the transform track.
	 * Kept per section because whether the root is removed depends on the attachment when the section starts, which can
	 * differ between sections.
	 */
	bool bRootWasRemoved = false;

	/** True while this section is actively being recorded */
	bool bIsRecording = false;
};

class FMovieSceneAnimationTrackRecorderFactory : public IMovieSceneTrackRecorderFactory
{
public:
	virtual ~FMovieSceneAnimationTrackRecorderFactory() = default;

	UE_API virtual bool CanRecordObject(class UObject* InObjectToRecord) const override;
	UE_API virtual UMovieSceneTrackRecorder* CreateTrackRecorderForObject() const override;

	virtual bool CanRecordProperty(class UObject* InObjectToRecord, class FProperty* InPropertyToRecord) const override { return false; }
	virtual UMovieSceneTrackRecorder* CreateTrackRecorderForProperty(UObject* InObjectToRecord, const FName& InPropertyToRecord) const override { return nullptr; }

	virtual FText GetDisplayName() const override { return NSLOCTEXT("MovieSceneAnimationTrackRecorderFactory", "DisplayName", "Animation Track"); }
	virtual TSubclassOf<UMovieSceneTrackRecorderSettings> GetSettingsClass() const override { return UMovieSceneAnimationTrackRecorderSettings::StaticClass(); }

	virtual bool IsSerializable() const override { return true; }
	virtual FName GetSerializedType() const override { return FName("Animation"); }
};

UCLASS(MinimalAPI, BlueprintType)
class UMovieSceneAnimationTrackRecorder : public UMovieSceneTrackRecorder
{
	GENERATED_BODY()
protected:
	// UMovieSceneTrackRecorder Interface
	UE_API virtual void CreateTrackImpl() override;
	UE_API virtual void FinalizeTrackImpl() override;
	UE_API virtual void CancelTrackImpl() override;
	UE_API virtual void RecordSampleImpl(const FQualifiedFrameTime& CurrentTime) override;
	UE_API virtual void StopRecordingImpl() override;
	UE_API virtual EMovieSceneTrackRecorderPauseResult PauseRecordingImpl(const FTimecode& InPauseTimecode, const FFrameNumber& InPauseFrame) override;
	UE_API virtual void ResumeRecordingImpl(const FTimecode& InResumeTimecode, const FFrameNumber& InResumeFrame) override;
	virtual bool CanBePaused() const override { return true; }
	UE_API virtual bool HandleTargetReplacedOnResume(UObject* InNewObject) override;
	virtual void SetSavedRecordingDirectory(const FString& InDirectory) override
	{
		AnimationSerializer.SetLocalCaptureDir(InDirectory);
	}
	/**
	 * Loads the serialized animation stream and rebuilds a single section from it. Only the first section recording is serialized,
	 * so a take that was paused, changed skeleton or had its recorder stop itself only recovers the animation recorded before that point.
	 * @todo: Known limitation, to be corrected by serializing every section recording.
	 */
	UE_API virtual bool LoadRecordedFile(const FString& InFileName, UMovieScene *InMovieScene, TMap<FGuid, AActor*>& ActorGuidToActorMap, TFunction<void()> InCompletionCallback) override;
	UE_API virtual UMovieSceneSection* GetMovieSceneSection() const override;
	// UMovieSceneTrackRecorder Interface

public:
	/** Returns true if any section recording removed the root motion from its bones. */
	UE_API bool RootWasRemoved() const;
	UE_API void RemoveRootMotion();
	UE_DEPRECATED(5.5, "Use the ProcessRecordedTimes method that takes a FProcessRecordedTimeParams struct.")
	UE_API void ProcessRecordedTimes(const FString& HoursName, const FString& MinutesName, const FString& SecondsName, const FString& FramesName, const FString& SubFramesName, const FString& SlateName, const FString& Slate);

	/** Apply time code data to the animation track. */
	UE_API void ProcessRecordedTimes(const FProcessRecordedTimeParams& InParams);

	/** Returns the AnimSequence of the first section recording (captured at recording start) */
	UE_API UAnimSequence* GetAnimSequence() const;

	/** Returns the SkeletalMesh of the first section recording (captured at recording start) */
	UE_API USkeletalMesh* GetSkeletalMesh() const;

	USkeletalMeshComponent* GetSkeletalMeshComponent() const { return SkeletalMeshComponent.Get(); }
	/**
	 * Returns the transform of the component relative to its actor when the track was created. The recorded component
	 * can be replaced on resume, so anything working per section should use FSkeletalAnimationSectionRecording::ComponentTransform.
	 */
	const FTransform& GetComponentTransform() const { return ComponentTransform; }

	/** Returns the initial root transform of the first section recording, captured when the section closes */
	UE_API const FTransform& GetInitialRootTransform() const;

	/** Returns the sections recordings for the recorded component, in timeline order. */
	const TArray<FSkeletalAnimationSectionRecording>& GetSectionRecordings() const { return SectionRecordings; }

private:
	/** Create a new Anim Sequence asset and assign it the current skeleton of the recorded component */
	UAnimSequence* CreateAnimationAssetAndSequence(const AActor* Actor, const FDirectoryPath& AnimationDirectory);

	/** Create a new MovieScene skeletal animation track which is used to create one or more skeletal animation sections */
	void CreateAnimTrack();

	/** Create a new MovieScene section and AnimSequence to record the current skeletal mesh. */
	bool CreateSectionRecording(FFrameNumber InStartFrame);

	/**
	 * Create and initialize a new Animation Recorder for the most recently created section recording, opening it
	 * at the given frame. If the Recorder could not be started, the section recording is left pending so that a
	 * later sample can retry it.
	 */
	void StartSectionRecording(FFrameNumber InStartFrame);

	/**
	 * Close the active section recording at the given frame, finishing its Animation Recorder. The end frame is
	 * clamped to at least one frame past the section's start, so a section closed on the tick it opened stays
	 * valid. Does nothing when no section recording is active.
	 */
	void StopSectionRecording(FFrameNumber InEndFrame);

	/**
	 * Tell the given section recording's Animation Recorder to finish recording, capturing its initial root
	 * transform first. Finishing is also what restores the component's LOD and animation tick settings that the
	 * Recorder overrode, so it must be called for every Recorder that was initialized, started or not.
	 */
	void FinishSectionRecorder(FSkeletalAnimationSectionRecording& SectionRecording);

	/** Returns the index of the active section recording */
	int32 GetActiveSectionRecordingIndex() const;

	/**
	 * Returns the index of the section recording whose Animation Recorder was never started, or INDEX_NONE if
	 * there is none. Only the most recent section recording can be pending, because creating another is blocked
	 * for as long as one is.
	 */
	int32 GetPendingSectionRecordingIndex() const;

	/**
	 * Convert a sequence tick-resolution frame to a display frame. Section ranges are kept in tick
	 * resolution, but recorded frame counts and the Sequencer UI are in display frames, so diagnostics
	 * have to report the latter to be comparable with either.
	 */
	FFrameNumber ToDisplayFrame(FFrameNumber InTickFrame) const;

	/** Returns the skeleton of the recorded component's current skeletal mesh, or null if either of those is unset. */
	const USkeleton* GetRecordedComponentSkeleton() const;

	/**
	 * Returns true if the given skeletal mesh and skeleton are the ones the most recent section recording was created
	 * for, meaning that recording from them is a continuation rather than a skeleton change. Returns true when there
	 * is no section recording to compare against. The reference comes from the section recordings, so it stays valid
	 * when the recorded component is replaced.
	 */
	bool MatchesLastSectionRecording(const USkeletalMesh* InSkeletalMesh, const USkeleton* InSkeleton) const;

	/** Returns true if the recorded component is in a state that a new section recording can be started for. */
	bool CanStartSectionRecording() const;

	/**
	 * Returns true if the recorded component has changed such that the active section recording can no longer
	 * produce valid data. This covers only the changes the Animation Recorder does not detect for itself, namely
	 * the component becoming invalid or unregistered, and its skeletal mesh or skeleton being swapped.
	 */
	bool HasRecordingBecomeInvalid(FFrameNumber InCurrentFrame) const;

private:
	/** The sections recordings for the recorded component, in timeline order. */
	TArray<FSkeletalAnimationSectionRecording> SectionRecordings;

	/** The MovieScene Track where new MovieScene sections are added. */
	TWeakObjectPtr<UMovieSceneSkeletalAnimationTrack> AnimTrack;

	/** The SkeletalMeshComponent recorded by this track recorder. */
	TWeakObjectPtr<class USkeletalMeshComponent> SkeletalMeshComponent;

	/** Most recent frame RecordSampleImpl was called with, used to end the final section at StopRecording. */
	TOptional<FFrameNumber> LastRecordedFrame;

	/** Local transform of the component we are recording */
	FTransform ComponentTransform;

	/** The component ComponentTransform was captured from in CreateTrackImpl. */
	TWeakObjectPtr<USkeletalMeshComponent> ComponentTransformSource;

	bool bAnimationRecorderCreated = false;

	/** True when CreateTrackImpl found no skeletal mesh, until a valid mesh is assigned and the first section actually starts recording. */
	bool bFirstSectionDeferred = false;

	/**
	 * True from a resume until a section has started recording again. While set, a mesh and skeleton that match the last
	 * section recording count as a continuation across the pause, so opening a section for them is not gated by
	 * bHandleSkeletonChanges.
	 */
	bool bOpenSectionOnResume = false;

	/** True if RecordSampleImpl tried to initialize the AnimationRecorder on the first sample
	    but ObjectToRecord's weak pointer was already null (typically because the source
	    SkeletalMeshComponent was destroyed between CreateTrack and the first sample). When set,
	    further initialization attempts are skipped and the failure is surfaced on record finish
	    to the user through the editor Message Log. */
	bool bRecordingFailedToStart = false;

	/** Previous Seconds to calc Delta used by Animation Recorder **/
	float PreviousSeconds = 0.0f;

	/** Serializer */
	FAnimationSerializer AnimationSerializer;
};

#undef UE_API
