// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"
#include "GameFramework/Actor.h"
#include "MovieScene.h"
#include "MovieSceneSequenceID.h"
#include "MovieSceneTrackRecorder.h"
#include "IMovieSceneTrackRecorderFactory.h"
#include "MovieScene3DAttachTrackRecorder.generated.h"

#define UE_API TAKETRACKRECORDERS_API

class UMovieScene3DAttachTrack;
class UMovieScene3DAttachSection;
class USceneComponent;

class FMovieScene3DAttachTrackRecorderFactory : public IMovieSceneTrackRecorderFactory
{
public:
	virtual ~FMovieScene3DAttachTrackRecorderFactory() = default;

	UE_API virtual bool CanRecordObject(class UObject* InObjectToRecord) const override;
	UE_API virtual UMovieSceneTrackRecorder* CreateTrackRecorderForObject() const override;

	// Attachment isn't based on any particular property
	virtual bool CanRecordProperty(class UObject* InObjectToRecord, class FProperty* InPropertyToRecord) const override { return false; }
	virtual UMovieSceneTrackRecorder* CreateTrackRecorderForProperty(UObject* InObjectToRecord, const FName& InPropertyToRecord) const override { return nullptr; }

	UE_API virtual bool CanCreateTrackRecorderForHost(const IMovieSceneTrackRecorderHost* Host, UObject* ObjectToRecord) const override;

	virtual FText GetDisplayName() const override { return NSLOCTEXT("MovieScene3DAttachTrackRecorderFactory", "DisplayName", "Attach Track"); }
};

UCLASS(MinimalAPI, BlueprintType)
class UMovieScene3DAttachTrackRecorder : public UMovieSceneTrackRecorder
{
	GENERATED_BODY()
protected:
	// UMovieSceneTrackRecorder Interface
	UE_API virtual void RecordSampleImpl(const FQualifiedFrameTime& CurrentTime) override;
	UE_API virtual void FinalizeTrackImpl() override;
	UE_API virtual void CancelTrackImpl() override;
	UE_API virtual void ResumeRecordingImpl(const FTimecode& InResumeTimecode, const FFrameNumber& InResumeFrame) override;
	UE_API virtual bool HandleTargetReplacedOnResume(UObject* InNewObject) override;
	virtual bool CanBePaused() const override { return true; }
	// ~UMovieSceneTrackRecorder Interface

private:
	/** Resolve the root component of the object to record. */
	USceneComponent* GetRecordRootComponent() const;

	/** Returns true if the object to record is a scene component rather than an actor. */
	bool IsRecordingComponent() const;

	/**
	 * Record the attachment of the object at InFrame. An unchanged attachment extends the current section to InFrame. A changed one ends it
	 * exclusively at InFrame and opens any new section at InFrame, so the change lines up with the frame the transform track starts recording
	 * in the new space. On a resume (bInIsResume), a section held across the pause is also ended at InFrame if the object did not come back.
	 */
	void RecordAttachmentAtFrame(const FFrameNumber& InFrame, bool bInIsResume);

	/** End the current section exclusively at InFrame, without moving its end earlier than it already is. Does not clear MovieSceneSection. */
	void EndCurrentSectionAtFrame(const FFrameNumber& InFrame);

	/** Set the binding of the current active section to InAttachedToActor. */
	void SetCurrentSectionBinding(AActor* InAttachedToActor);

	/** Finalize MovieSceneSection and set it to null to close off this section and force a new section in the future. */
	void FinalizeActiveSection();

	/** Section to record to */
	TWeakObjectPtr<class UMovieScene3DAttachSection> MovieSceneSection;
	/** Guid in that section.. todo if more than one section put in arrays*/
	FGuid Guid;

	/** Track we are recording to */
	TWeakObjectPtr<class UMovieScene3DAttachTrack> AttachTrack;

	/** Track the actor we are attached to */
	TWeakObjectPtr<class AActor> ActorAttachedTo;

	/** Cached sequence ID for the attach target when it is not being recorded, set during RecordSampleImpl */
	TOptional<FMovieSceneSequenceID> CachedTargetSequenceID;

	/** Track the component we are attached to. Moving to another component of the same actor starts a new section. */
	TWeakObjectPtr<USceneComponent> ComponentAttachedTo;

	/** Track the socket we are attached to. Moving to another socket starts a new section. */
	FName SocketAttachedTo;

	/**
	 * Parent a recorded component had when first sampled, if that parent belongs to the component's own actor and spawning from the spawnable
	 * template restores the attachment. No section is recorded while the component keeps it and ComponentBaselineAttachSocketName. Unset for a
	 * component that started unattached, attached to another actor, or attached to a construction script component.
	 */
	TWeakObjectPtr<USceneComponent> ComponentBaselineAttachParent;

	/** Socket on ComponentBaselineAttachParent a recorded component had when first sampled. */
	FName ComponentBaselineAttachSocketName;

	/** Whether the baseline attachment of a recorded component has been sampled. */
	bool bHasComponentBaselineAttachment = false;

	/** Every section this recorder has added to AttachTrack during the take. Activated on finalize and removed on cancel. */
	TArray<TWeakObjectPtr<UMovieScene3DAttachSection>> RecordedSections;
};

#undef UE_API
