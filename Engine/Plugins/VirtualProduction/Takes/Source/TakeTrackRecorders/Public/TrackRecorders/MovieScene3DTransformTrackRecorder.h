// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/UnrealString.h"
#include "MovieScene.h"
#include "MovieSceneTrackRecorder.h"
#include "IMovieSceneTrackRecorderFactory.h"
#include "Curves/RichCurve.h"
#include "Serializers/MovieSceneTransformSerialization.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "TakesCoreLog.h"
#include "MovieScene3DTransformTrackRecorder.generated.h"

#define UE_API TAKETRACKRECORDERS_API

class FMovieScene3DTransformTrackRecorder;
class UMovieScene3DTransformTrack;
class UMovieScene3DTransformTrack;
class UMovieSceneAnimationTrackRecorder;
class USceneComponent;
class UTakeRecorderActorSource;
struct FActorRecordingSettings;
struct FTrackRecorderSettings;

DECLARE_LOG_CATEGORY_EXTERN(TransformSerialization, Verbose, All);

namespace UE::TakesCore
{
class FActorSequenceInformation;
} // namespace UE::TakesCore


class FMovieScene3DTransformTrackRecorderFactory : public IMovieSceneTrackRecorderFactory
{
public:
	virtual ~FMovieScene3DTransformTrackRecorderFactory() = default;

	UE_API virtual bool CanRecordObject(class UObject* InObjectToRecord) const override;
	UE_API virtual UMovieSceneTrackRecorder* CreateTrackRecorderForObject() const override;

	// takerecorder-todo: This should also record "Transform" variable properties, because they can be marked as interp
	virtual bool CanRecordProperty(class UObject* InObjectToRecord, class FProperty* InPropertyToRecord) const override { return false; }
	virtual UMovieSceneTrackRecorder* CreateTrackRecorderForProperty(UObject* InObjectToRecord, const FName& InPropertyToRecord) const override { return nullptr; }

	virtual FText GetDisplayName() const override { return NSLOCTEXT("MovieScene3DTransformTrackRecorderFactory", "DisplayName", "Transform Track"); }

	virtual bool IsSerializable() const override { return true; }
	virtual FName GetSerializedType() const override { return FName("Transform"); }
};

/** Structure used to buffer up transform keys. Keys are inserted into tracks in FinalizeTrack() */
namespace UE::TrackRecorders
{
struct FBufferedTransformKeys
{

	TArray<FFrameNumber> Times;
	TArray<double> LocationX, LocationY, LocationZ;
	TArray<double> RotationX, RotationY, RotationZ;
	TArray<double> ScaleX, ScaleY, ScaleZ;
	//Currently used only when needed when collapsing when ProcessingAnimation()
	TArray<FQuat> CachedQuats;

	void Add(const FTransform& InTransform, FFrameNumber InKeyTime)
	{
		Times.Add(InKeyTime);
		Add(InTransform);
	}

	void Add(const FTransform& InTransform)
	{
		LocationX.Add(InTransform.GetTranslation().X);
		LocationY.Add(InTransform.GetTranslation().Y);
		LocationZ.Add(InTransform.GetTranslation().Z);

		FRotator WoundRoation = InTransform.Rotator();
		RotationX.Add(WoundRoation.Roll);
		RotationY.Add(WoundRoation.Pitch);
		RotationZ.Add(WoundRoation.Yaw);

		ScaleX.Add(InTransform.GetScale3D().X);
		ScaleY.Add(InTransform.GetScale3D().Y);
		ScaleZ.Add(InTransform.GetScale3D().Z);
	}


	void Reset()
	{
		Times.Reset();
		LocationX.Reset(); LocationY.Reset(); LocationZ.Reset();
		RotationX.Reset(); RotationY.Reset(); RotationZ.Reset();
		ScaleX.Reset(); ScaleY.Reset(); ScaleZ.Reset();
	}

	void Reserve(int32 Num, bool bReserveTime = false)
	{
		if (bReserveTime)
		{
			Times.Reserve(Num);
		}
		LocationX.Reserve(Num); LocationY.Reserve(Num); LocationZ.Reserve(Num);
		RotationX.Reserve(Num); RotationY.Reserve(Num); RotationZ.Reserve(Num);
		ScaleX.Reserve(Num); ScaleY.Reserve(Num); ScaleZ.Reserve(Num);
	}

	int32 Num() const
	{
		return Times.Num();
	}

	void CreateCachedQuats()
	{
		CachedQuats.SetNum(RotationX.Num());
		for (int32 Index = 0; Index < RotationX.Num(); ++Index)
		{
			CachedQuats[Index] = FQuat(FRotator(RotationY[Index], RotationZ[Index], RotationX[Index]));
		}
	}


	void GetValueFromIndex(int32 CurIndex, FVector& OutLocation, FQuat& OutQuat, FVector& OutScale)
	{
		OutLocation.X = LocationX[CurIndex];
		OutLocation.Y = LocationY[CurIndex];
		OutLocation.Z = LocationZ[CurIndex];

		OutQuat = CachedQuats[CurIndex];

		OutScale.X = ScaleX[CurIndex];
		OutScale.Y = ScaleY[CurIndex];
		OutScale.Z = ScaleZ[CurIndex];
	}

	//normalized 0-1
	float GetU(const FFrameNumber& Time, const FFrameNumber& PrevKeyTime, const FFrameNumber& NextKeyTime)
	{
		return  (float)(Time.Value - PrevKeyTime.Value) / (float)(NextKeyTime.Value - PrevKeyTime.Value);
	}


	//Get Values at the current Time using linear inteprolation. Uses CurIndex to do the linear search for next Time Value
	//as an optimization since we will be calling this function sequentially
	void GetValue(const FFrameNumber& Time, int32& CurIndex, FVector& OutLocation, FQuat& OutQuat, FVector& OutScale)
	{
		if (Time < Times[CurIndex])
		{
			if (CurIndex == 0)
			{
				GetValueFromIndex(CurIndex, OutLocation, OutQuat, OutScale);
			}
			else
			{
				FVector PrevLocation, PrevScale;
				FQuat PrevQuat;
				GetValueFromIndex(CurIndex - 1, PrevLocation, PrevQuat, PrevScale);
				GetValueFromIndex(CurIndex, OutLocation, OutQuat, OutScale);
				float u = GetU(Time, Times[CurIndex - 1], Times[CurIndex]);
				//cbb are there simd versions of linear interp?
				OutLocation.X = PrevLocation.X + (OutLocation.X - PrevLocation.X) * u;
				OutLocation.Y = PrevLocation.Y + (OutLocation.Y - PrevLocation.Y) * u;
				OutLocation.Z = PrevLocation.Z + (OutLocation.Z - PrevLocation.Z) * u;

				OutQuat = FQuat::Slerp(PrevQuat, OutQuat, u);

				OutScale.X = PrevScale.X + (OutScale.X - PrevScale.X) * u;
				OutScale.Y = PrevScale.Y + (OutScale.Y - PrevScale.Y) * u;
				OutScale.Z = PrevScale.Z + (OutScale.Z - PrevScale.Z) * u;
			}
		}
		else if (Time == Times[CurIndex])
		{
			GetValueFromIndex(CurIndex, OutLocation, OutQuat, OutScale);
			if (CurIndex < (Times.Num() - 1))
			{
				++CurIndex;
			}
		}

		else  // Time > Times[CurIndex]
		{
			if (CurIndex == Times.Num() - 1)
			{
				GetValueFromIndex(CurIndex, OutLocation, OutQuat, OutScale);
			}
			else
			{
				//shouldn't ever happen.
				UE_LOGF(LogTakesCore, Log, "Error When Collapsing Animation and Transform");

			}
		}
	}

	void PostMultTransform(const FTransform &Transform)
	{
		CreateCachedQuats(); //do stuff in quat space to avoid flips
		FVector OurLocation, OurScale;
		FQuat OurQuat;
		FTransform OurTransform;
		for (int32 CurIndex = 0; CurIndex < Times.Num(); ++CurIndex)
		{
			GetValueFromIndex(CurIndex, OurLocation, OurQuat, OurScale);
			OurTransform = FTransform(OurQuat, OurLocation, OurScale);

			OurTransform = OurTransform * Transform;
			//OurTransform = OurTransform * Transform.Inverse();
			LocationX[CurIndex] = OurTransform.GetTranslation().X;
			LocationY[CurIndex] = OurTransform.GetTranslation().Y;
			LocationZ[CurIndex] = OurTransform.GetTranslation().Z;

			FRotator WoundRoation = OurTransform.Rotator();
			RotationX[CurIndex] = WoundRoation.Roll;
			RotationY[CurIndex] = WoundRoation.Pitch;
			RotationZ[CurIndex] = WoundRoation.Yaw;

			ScaleX[CurIndex] = OurTransform.GetScale3D().X;
			ScaleY[CurIndex] = OurTransform.GetScale3D().Y;
			ScaleZ[CurIndex] = OurTransform.GetScale3D().Z;
		}
	}
	/**
	Collapse the passed in Additve onto myself, returning
	a new FBufferedTransformKeys
	*/
	FBufferedTransformKeys Collapse(FBufferedTransformKeys& AddLayer)
	{
		if (Num() >= 0 && AddLayer.Num() > 0)
		{
			FBufferedTransformKeys CollapsedTransforms;
			//First merge the two Times Array.
			TArray<FFrameNumber> NewTimes;
			NewTimes.Reserve(Num() + AddLayer.Num());
			int32 OurIndex = 0;
			int32 AddIndex = 0;
			while (OurIndex < Num() && AddIndex < AddLayer.Num())
			{
				if (Times[OurIndex] < AddLayer.Times[AddIndex])
				{
					NewTimes.Add(Times[OurIndex++]);
					if (OurIndex == Num()) //at end move over the AddLayer Times
					{
						while (AddIndex < AddLayer.Num())
						{
							NewTimes.Add(AddLayer.Times[AddIndex++]);
						}
					}
				}
				else
				{
					NewTimes.Add(AddLayer.Times[AddIndex++]);
					if (AddIndex == AddLayer.Num())//at end move our Times
					{
						while (OurIndex < Num())
						{
							NewTimes.Add(Times[OurIndex++]);
						}
					}
				}
			}
			CreateCachedQuats();
			AddLayer.CreateCachedQuats();
			OurIndex = 0;
			AddIndex = 0;
			FVector OurLocation, OurScale, AddLocation, AddScale;
			FQuat OurQuat, AddQuat;
			FTransform OurTransform, AddTransform;
			CollapsedTransforms.Reserve(NewTimes.Num());
			for (FFrameNumber Time : NewTimes)
			{
				GetValue(Time, OurIndex, OurLocation, OurQuat, OurScale);
				OurTransform = FTransform(OurQuat, OurLocation, OurScale);
				AddLayer.GetValue(Time, AddIndex, AddLocation, AddQuat, AddScale);
				AddTransform = FTransform(AddQuat, AddLocation, AddScale);
				OurTransform *= AddTransform;
				CollapsedTransforms.Add(OurTransform);
			}
			CollapsedTransforms.Times = MoveTemp(NewTimes);

			//with list of sorted times we go through and 
			return CollapsedTransforms;// will due NRVO or ::move failing that.
		}
		else
		{
			return *this;
		}
	}
};
}; // namespace UE::TrackRecorders

UCLASS(MinimalAPI, BlueprintType)
class UMovieScene3DTransformTrackRecorder : public UMovieSceneTrackRecorder
{
	GENERATED_BODY()
protected:
	UMovieScene3DTransformTrackRecorder(const FObjectInitializer& ObjInit)
		: Super(ObjInit)
		, InterpolationMode(ERichCurveInterpMode::RCIM_Cubic)
	{
	}

	// UMovieSceneTrackRecorder Interface
	UE_API virtual void CreateTrackImpl() override;
	UE_API virtual void FinalizeTrackImpl() override;
	UE_API virtual void StopRecordingImpl() override;
	UE_API virtual void RecordSampleImpl(const FQualifiedFrameTime& CurrentTime) override;
	virtual UMovieSceneSection* GetMovieSceneSection() const override { return Cast<UMovieSceneSection>(MovieSceneSection.Get()); }
	// ~UMovieSceneTrackRecorder Interface

public:
	virtual void SetSavedRecordingDirectory(const FString& InDirectory) override
	{
		TransformSerializer.SetLocalCaptureDir(InDirectory);
	}

	/**
	 * Loads the serialized transform stream and rebuilds a section from it.
	 *
	 * A recording that was paused produces multiple sections, but the serialized frame stream is a flat list of absolute frame times with no section boundaries in it,
	 * so a reload necessarily collapses back to a single section spanning the whole take. Nothing in the file identifies where the pauses were.
	 * The serializer is deliberately left open across a pause rather than being closed and reopened. OpenForWrite truncates and the load path
	 * derives one filename per (type, object).
	 */
	UE_API virtual bool LoadRecordedFile(const FString& InFileName, UMovieScene *InMovieScene, TMap<FGuid, AActor*>& ActorGuidToActorMap,  TFunction<void()> InCompletionCallback) override;
	UE_API void PostProcessAnimationData(UMovieSceneAnimationTrackRecorder* AnimTrackRecorder);

protected:
	// UMovieSceneTrackRecorder Interface
	UE_API virtual EMovieSceneTrackRecorderPauseResult PauseRecordingImpl(const FTimecode& InPauseTimecode, const FFrameNumber& InPauseFrame) override;
	UE_API virtual void ResumeRecordingImpl(const FTimecode& InResumeTimecode, const FFrameNumber& InResumeFrame) override;
	virtual bool CanBePaused() const override { return true; }
	UE_API virtual bool HandleTargetReplacedOnResume(UObject* InNewObject) override;
	UE_API virtual void CancelTrackImpl() override;
	// ~UMovieSceneTrackRecorder Interface

private:
	/** Per-section state retained for work that can only run once every section is closed. */
	struct FTransformSectionRecording
	{
		/** The recorded section. */
		TWeakObjectPtr<UMovieScene3DTransformSection> Section;

		/** Keys recorded into this section. Baked into its channels in FinalizeTrackImpl. */
		UE::TrackRecorders::FBufferedTransformKeys Keys;

		/** The transform this section's channels default to. Set from its first sample, then adjusted for root motion and attachment before baking. */
		TOptional<FTransform> DefaultTransform;

		/** Transform at this section's first key, set when its keys are baked. Used to collapse a redundant section to a constant default. */
		FTransform FirstTransform = FTransform::Identity;
	};

	/**
	 * Hand the keys buffered so far to the section they were recorded into and clear the active section. Keys are
	 * deliberately not baked here: PostProcessAnimationData layers root motion onto every section's keys, so none of
	 * them can be written to channels until it has run. Does nothing without an active section, so it is safe to
	 * call more than once.
	 */
	void CloseActiveSection();

	/**
	 * Bake a closed section's keys into its channels, applying attachment compensation and rotation rewinding first, then
	 * activate the section and run the channel optimizations and redundant track reset.
	 */
	void FinalizeSection(FTransformSectionRecording& InOutSectionRecording, const FTrackRecorderSettings& InTrackRecorderSettings);

#if WITH_EDITOR
	/**
	 * A root motion key, kept as a whole transform until it is added to a section so that it is only split into
	 * channels once.
	 */
	struct FRootMotionKey
	{
		/** The frame on the sequence timeline. */
		FFrameNumber Frame;

		/** The root bone transform, relative to the recorded actor. */
		FTransform Transform;
	};

	/**
	 * Assemble the root motion of every recorded animation section into one set of keys laid out on the sequence
	 * timeline. A paused recording produces several animation sections, each starting its own AnimSequence at time
	 * zero, so each one's keys are offset by the frame its section begins at.
	 */
	TArray<FRootMotionKey> BuildAnimationRootMotionKeys(const UMovieSceneAnimationTrackRecorder& InAnimTrackRecorder) const;

	/**
	 * Replace or layer the portion of the assembled root motion that falls inside InKeyRange onto the section's keys. InKeyRange
	 * is the span of the timeline the section owns, which may be wider than the section's own range.
	 */
	void ApplyRootMotionToSection(FTransformSectionRecording& InOutSectionRecording, const TArray<FRootMotionKey>& InRootMotionKeys, const TRange<FFrameNumber>& InKeyRange) const;
#endif // WITH_EDITOR

	UE_API bool ResolveTransformToRecord(FTransform& TransformToRecord);

	/**
	 * Returns true if the actor that owns InAttachParent is being recorded or is controlled by a sequence, so an attach section can bind to it.
	 * Re-caches the parent's sequence information when InAttachParent changes. Returns false if InAttachParent is null or there is no owning source.
	 */
	bool IsAttachParentActorRecordedOrControlled(USceneComponent* InAttachParent);

	/**
	 * Returns true if an actor transform attached to InAttachParent is recorded in world space rather than relative to it, as the attach record
	 * behaviour gives it no attach section. Re-caches the parent's sequence information when InAttachParent changes.
	 */
	bool ShouldCaptureWorldSpaceTransform(USceneComponent* InAttachParent);

	/**
	 * Returns true if the transform of InComponent is recorded relative to TemplateAttachParent rather than to its attach parent, as it plays back
	 * under the parent the host's spawnable template gives it. Applies only to a component attached to another actor's component at some point
	 * during the track, for a host whose template detaches it from that actor: while unattached, or while attached to any parent other than
	 * TemplateAttachParent with no attach section for it. Every other component keeps its relative transform. Latches bWasAttachedToAnotherActor.
	 */
	bool ShouldRecordRelativeToTemplateParent(USceneComponent& InComponent);

	/**
	 * Returns true if an attach section applies to InComponent while attached to InAttachParent: the host has an attach track recorder for
	 * InComponent, and the actor that owns InAttachParent is recorded or controlled by a sequence, so that recorder binds a section to it.
	 * The host is only asked again once InAttachParent changes, as an attach recorder is only added during a take when the attach parent changes.
	 */
	bool HasComponentAttachSection(const USceneComponent& InComponent, USceneComponent& InAttachParent);

	/**
	 * Returns the transform of InComponent in the space it plays back in from the spawnable template while no attach section applies: relative
	 * to TemplateAttachParent if set, otherwise world space. Absolute axes are always world space.
	 */
	FTransform GetTransformRelativeToTemplateParent(const USceneComponent& InComponent) const;

	UE_API bool ShouldAddNewKey(const FTransform& TransformToRecord);
	UE_API void SetUpDefaultTransform();

	/** Add the transform to the buffered transforms at the given frame. Also adds it to the TransformSerializer. */
	void BufferTransform(const FTransform& InTransform, const FFrameNumber& InFrame);

	/** Resolve the name of the target object, returning Unnamed_Actor if the target is not valid. */
	FString ResolveTargetObjectName() const;

private:
	/** Track to record to */
	TWeakObjectPtr<class UMovieScene3DTransformTrack> MovieSceneTrack;

	/** Section to record to */
	TWeakObjectPtr<UMovieScene3DTransformSection> MovieSceneSection;

	/** Every section closed so far this take, in timeline order. Their keys are baked in FinalizeTrackImpl. */
	TArray<FTransformSectionRecording> SectionRecordings;

	/** Buffer of transform keys. Keys are inserted into tracks in FinalizeTrack() */
	UE::TrackRecorders::FBufferedTransformKeys BufferedTransforms;

	/** The default transform this recording starts with */
	TOptional<FTransform> DefaultTransform;

	/** Flag indicating that some time while this recorder was active an attachment was also in place */
	bool bWasAttached;

	/** What Interpolation mode does the resulting Transform Track use? */
	ERichCurveInterpMode InterpolationMode;
	
	/** Previous Value And Frame used for checking previous values */
	FTransform PreviousValue;
	bool bSetFirstKey;
	TOptional<FFrameNumber> PreviousFrame;

	/**Serializer */
	FTransformSerializer TransformSerializer;

	/** Active attach parent. Can be nullptr */
	TWeakObjectPtr<USceneComponent> ActiveAttachParent;

	/** Cached sequence information about the attach parent. */
	TSharedPtr<class UE::TakesCore::FActorSequenceInformation> AttachParentSequenceInformation;

	/**
	 * For a recorded component, the parent it plays back under while no attach section applies. For a component created by a Blueprint's simple
	 * construction script, the parent that script attaches it to on spawn. Otherwise its attach parent within its own actor when the track is
	 * created, as kept by the spawnable template. Null if it was unattached or attached to another actor's component then, or if that parent was
	 * destroyed and no replacement was found for it on resume.
	 */
	TWeakObjectPtr<USceneComponent> TemplateAttachParent;

	/** The path of TemplateAttachParent relative to its owner, used to find it on the owner of a component that replaced the recorded one on resume. */
	FString TemplateAttachParentPath;

	/** The socket of TemplateAttachParent that the recorded component plays back attached to. */
	FName TemplateAttachSocketName;

	/** Whether the host had an attach track recorder for the recorded component when last asked. Once true, it stays true for the track. */
	bool bHasAttachTrackRecorder = false;

	/** The attach parent of the recorded component when the host was last asked for its attach track recorder. Null if it has not been asked. */
	TWeakObjectPtr<USceneComponent> AttachTrackRecorderQueryParent;

	/** True once the recorded component has been attached to another actor's component during the track. */
	bool bWasAttachedToAnotherActor = false;

	/** An array of UMovieSceneSections that may need removal one finalize. Weak pointers as they may expire earlier. */
	TArray<TWeakObjectPtr<UMovieSceneSection>> SectionsToRemoveOnFinalize;
};

#undef UE_API
