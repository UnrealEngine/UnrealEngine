// Copyright Epic Games, Inc. All Rights Reserved.

#include "TrackRecorders/MovieScene3DAttachTrackRecorder.h"
#include "Tracks/MovieScene3DAttachTrack.h"
#include "Sections/MovieScene3DAttachSection.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "LevelSequence.h"
#include "TakeTrackRecordersUtils.h"
#include "ActorSequenceInformation.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieScene3DAttachTrackRecorder)

bool FMovieScene3DAttachTrackRecorderFactory::CanRecordObject(UObject* InObjectToRecord) const
{
	return InObjectToRecord->IsA<AActor>();
}

UMovieSceneTrackRecorder* FMovieScene3DAttachTrackRecorderFactory::CreateTrackRecorderForObject() const
{
	return NewObject<UMovieScene3DAttachTrackRecorder>();
}

bool FMovieScene3DAttachTrackRecorderFactory::CanCreateTrackRecorderForHost(const IMovieSceneTrackRecorderHost* Host, UObject* ObjectToRecord) const
{
	if (Host == nullptr)
	{
		return IMovieSceneTrackRecorderFactory::CanCreateTrackRecorderForHost(Host, ObjectToRecord);
	}

	switch (Host->GetTrackRecorderSettings().AttachRecordBehaviour)
	{
		case ETakeRecorderAttachRecordBehaviour::Attachments:
		{
			if (AActor* TargetActor = Cast<AActor>(ObjectToRecord))
			{
				AActor* ParentActor = TargetActor->GetAttachParentActor();

				if (ParentActor == nullptr)
				{
					return false;
				}

				// Is the parent controlled by a sequence? If it is, return true now
				if (UE::TakesCore::FActorSequenceInformation ParentSeqInfo(Host->GetRootLevelSequence(), ParentActor);
					ParentSeqInfo.IsControlledBySequence())
				{
					return true;
				}
				// Attachment behaviour will not add any parents automatically, so they should already be in the record source if they are being recorded.
				return Host->IsOtherActorBeingRecorded(ParentActor);
			}
			return false;
		}
		case ETakeRecorderAttachRecordBehaviour::Hierarchy:
		{
			if (AActor* TargetActor = Cast<AActor>(ObjectToRecord))
			{
				// If we have a valid parent, then we will also be recording it in this mode.
				return TargetActor->GetAttachParentActor() != nullptr;
			}
			return false;
		}
		case ETakeRecorderAttachRecordBehaviour::ProjectDefault:
		case ETakeRecorderAttachRecordBehaviour::None:
			return false;
		default: checkNoEntry();
	}
	return false;
}

void UMovieScene3DAttachTrackRecorder::RecordSampleImpl(const FQualifiedFrameTime& CurrentTime)
{
	AActor* ActorToRecord = Cast<AActor>(ObjectToRecord.Get());
	if (ActorToRecord)
	{
		FFrameRate TickResolution = MovieScene->GetTickResolution();
		FFrameNumber CurrentFrame = CurrentTime.ConvertTo(TickResolution).FloorToFrame();

		if (MovieSceneSection.IsValid())
		{
			MovieSceneSection->SetEndFrame(CurrentFrame);
		}

		// get attachment and check if the actor we are attached to is being recorded
		FName SocketName;
		FName ComponentName;
		AActor* AttachedToActor = UE::TakeTrackRecordersUtils::Private::GetAttachment(ActorToRecord, SocketName, ComponentName);

		// We need a target Guid for the parent. If the parent is being recorded, this needs to be the recording binding guid.
		// If it is not being recorded but it already exists within the sequence, then we need to get that guid.
		// If neither of the above is true, we can't record an attachment as the attachment relies on their being a binding.
		bool bIsControlledBySequence = false;
		const bool bTargetActorChanged = AttachedToActor == nullptr || AttachedToActor != ActorAttachedTo.Get();
		if (bTargetActorChanged)
		{
			Guid.Invalidate();
			CachedTargetSequenceID.Reset();
			if (AttachedToActor)
			{
				UE::TakesCore::FActorSequenceInformation SeqInfo(OwningTakeRecorderSource->GetRootLevelSequence(), AttachedToActor);
				if (OwningTakeRecorderSource->IsOtherActorBeingRecorded(AttachedToActor))
				{
					Guid = OwningTakeRecorderSource->GetRecordedActorGuid(AttachedToActor);
					CachedTargetSequenceID = OwningTakeRecorderSource->GetLevelSequenceID(AttachedToActor);
				}
				else if (SeqInfo.IsControlledBySequence())
				{
					bIsControlledBySequence = true;
					Guid = SeqInfo.GetCachedObjectBindingGuid();
					CachedTargetSequenceID = SeqInfo.GetControllingSequenceID();
				}
			}
		}

		if (Guid.IsValid())
		{
			// create the Section if we haven't already
			if (!AttachTrack.IsValid())
			{
				if (UMovieScene3DAttachTrack* ExistingTrack = MovieScene->FindTrack<UMovieScene3DAttachTrack>(ObjectGuid))
				{
					// Reuse an existing track to prevent double attach tracks on the same binding.
					AttachTrack = ExistingTrack;
				}
				else
				{
					AttachTrack = MovieScene->AddTrack<UMovieScene3DAttachTrack>(ObjectGuid);
				}
			}

			// check if we need a section or if the actor we are attached to has changed
			if (!MovieSceneSection.IsValid() || bTargetActorChanged)
			{
				// Explicitly clear out the existing movie scene section in case it was bTargetActorChanged that caused this to trigger.
				MovieSceneSection.Reset();

				if (const TArray<UMovieSceneSection*>& AllExistingSections = AttachTrack->GetAllSections();
					!AllExistingSections.IsEmpty())
				{
					if (UMovieScene3DAttachSection* ExistingSection = Cast<UMovieScene3DAttachSection>(AllExistingSections.Top()))
					{
						// reuse an existing section
						MovieSceneSection = ExistingSection;
					}
				}
				
				// If we failed to find an existing section, create a new one.
				if (!MovieSceneSection.IsValid())
				{
					MovieSceneSection = Cast<UMovieScene3DAttachSection>(AttachTrack->CreateNewSection());
					AttachTrack->AddSection(*MovieSceneSection);
				}

				MovieSceneSection->AttachSocketName = SocketName;
				MovieSceneSection->AttachComponentName = ComponentName;

				MovieSceneSection->TimecodeSource = MovieScene->GetEarliestTimecodeSource();
				MovieSceneSection->SetRange(TRange<FFrameNumber>(CurrentFrame, CurrentFrame));

				FMovieSceneSequenceID TargetSequenceID = CachedTargetSequenceID
					? *CachedTargetSequenceID
					: OwningTakeRecorderSource->GetLevelSequenceID(AttachedToActor);
				FMovieSceneSequenceID ThisSequenceID   = OwningTakeRecorderSource->GetSequenceID();

				FMovieSceneObjectBindingID NewBinding = UE::MovieScene::FRelativeObjectBindingID(ThisSequenceID, TargetSequenceID, Guid, OwningTakeRecorderSource->GetRootLevelSequence());
				MovieSceneSection->SetConstraintBindingID(NewBinding);
			}

			ActorAttachedTo = AttachedToActor;
		}
		else
		{
			// no attachment, so end the section recording if we have any
			MovieSceneSection = nullptr;
		}
	}
}

void UMovieScene3DAttachTrackRecorder::FinalizeTrackImpl()
{
	AActor* ActorToRecord = Cast<AActor>(ObjectToRecord.Get());
	if (ActorToRecord)
	{
		FName SocketName;
		FName ComponentName;
		AActor* AttachedToActor = UE::TakeTrackRecordersUtils::Private::GetAttachment(ActorToRecord, SocketName, ComponentName);
		//note this actor may no longer exist BUT we need to do this in finalize since the compilation only happens there.
		//fix would be to have a way to get the sequence id differently then doing the compilation above
		//or have another way to do cleanup
		if (MovieSceneSection.IsValid() && AttachedToActor)
		{
			if (!Guid.IsValid())
			{				
			#if WITH_EDITOR
				const FString ActorId = ActorToRecord->GetActorLabel();
			#else // WITH_EDITOR
				const FString ActorId = ActorToRecord->GetName();
			#endif // WITH_EDITOR

				UE_LOGF(LogTemp, Warning, "Could not find binding to attach (%ls) to its parent (%ls), perhaps (%ls) was not recorded?", *ActorId, *ActorId, *ActorId);
			}

			FMovieSceneSequenceID TargetSequenceID = CachedTargetSequenceID
				? *CachedTargetSequenceID
				: OwningTakeRecorderSource->GetLevelSequenceID(AttachedToActor);
			FMovieSceneSequenceID ThisSequenceID = OwningTakeRecorderSource->GetSequenceID();

			FMovieSceneObjectBindingID NewBinding = UE::MovieScene::FRelativeObjectBindingID(ThisSequenceID, TargetSequenceID, Guid, OwningTakeRecorderSource->GetRootLevelSequence());
			MovieSceneSection->SetConstraintBindingID(NewBinding);
		}
	}
}

