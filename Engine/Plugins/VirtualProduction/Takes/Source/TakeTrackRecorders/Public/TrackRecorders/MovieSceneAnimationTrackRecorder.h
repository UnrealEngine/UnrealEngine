// Copyright Epic Games, Inc. All Rights Reserved.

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
class UTakeRecorderActorSource;
struct FActorRecordingSettings;

/**
 * A finite-range skeletal animation recording, consisting of a MovieScene section, a Recorder instance,
 * and the AnimSequence that it produces.
 *
 * Usually, the track recorder will produce exactly one of these. However, if the skeletal mesh or skeleton
 * of the recorded component changes, another Section will be opened with a new Recorder and produce a new AnimSequence.
 */
struct FSkeletalAnimationSectionRecording
{
	/** The MovieScene section for this section recording */
	TWeakObjectPtr<UMovieSceneSkeletalAnimationSection> Section;

	/** The AnimSequence for this section recording */
	TWeakObjectPtr<UAnimSequence> AnimSequence;

	/** The SkeletalMesh the component had when this section was opened. */
	TWeakObjectPtr<USkeletalMesh> SkeletalMesh;

	/** The Recorder instance for this section recording */
	TSharedPtr<UE::AnimationRecording::IAnimRecorderInstance> Recorder;

	/** Root transform at this section's first frame, captured when the section closes. */
	FTransform InitialRootTransform = FTransform::Identity;

	/**
	 * The end frame of this section recording, set when the section is closed.
	 * An unset value indicates that the section is still open (if bIsRecording is true) or failed to initialize (if bIsRecording is false).
	 */
	TOptional<FFrameNumber> ExclusiveEndFrame;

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
	virtual void SetSavedRecordingDirectory(const FString& InDirectory) override
	{
		AnimationSerializer.SetLocalCaptureDir(InDirectory);
	}
	UE_API virtual bool LoadRecordedFile(const FString& InFileName, UMovieScene *InMovieScene, TMap<FGuid, AActor*>& ActorGuidToActorMap, TFunction<void()> InCompletionCallback) override;
	UE_API virtual UMovieSceneSection* GetMovieSceneSection() const override;
	// UMovieSceneTrackRecorder Interface

public:
	bool RootWasRemoved() const { return bRootWasRemoved; }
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

	/** Create and initialize a new Animation Recorder for the most recently create section recording. */
	void StartSectionRecording();

	/** Tell the active section recording's Animation Recorder to finish recording. */
	void StopSectionRecording(FFrameNumber InEndFrame);

	/** Returns the index of the active section recording */
	int32 GetActiveSectionRecordingIndex() const;

	/**
	 * Convert a sequence tick-resolution frame to a display frame. Section ranges are kept in tick
	 * resolution, but recorded frame counts and the Sequencer UI are in display frames, so diagnostics
	 * have to report the latter to be comparable with either.
	 */
	FFrameNumber ToDisplayFrame(FFrameNumber InTickFrame) const;

	/** Returns true if the recorded component's current skeletal mesh or skeleton has changed since the last recorded sample. */
	bool HasSkeletonChanged(FFrameNumber InCurrentFrame) const;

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

	bool bAnimationRecorderCreated = false;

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

	/** Root Was Removed*/
	bool bRootWasRemoved = true;
};

#undef UE_API
