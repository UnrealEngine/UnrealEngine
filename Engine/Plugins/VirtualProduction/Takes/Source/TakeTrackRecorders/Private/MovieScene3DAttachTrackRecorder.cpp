// Copyright Epic Games, Inc. All Rights Reserved.

#include "TrackRecorders/MovieScene3DAttachTrackRecorder.h"
#include "Tracks/MovieScene3DAttachTrack.h"
#include "Sections/MovieScene3DAttachSection.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "LevelSequence.h"
#include "TakeTrackRecordersUtils.h"
#include "ActorSequenceInformation.h"
#include "Components/SceneComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieScene3DAttachTrackRecorder)

namespace UE::Private::AttachTrackRecorder
{

/** From a component, get the attached actor parent. Also discovers the SocketName and ComponentName if attached. */
AActor* GetAttachmentActor(USceneComponent* InComponent, FName& SocketName, FName& ComponentName)
{
	if (USceneComponent* AttachedToComponent = UE::TakeTrackRecordersUtils::Private::GetAttachment(InComponent, SocketName, ComponentName))
	{
		return AttachedToComponent->GetOwner();
	}
	return nullptr;
}

} // namespace UE::Private::AttachTrackRecorder

bool FMovieScene3DAttachTrackRecorderFactory::CanRecordObject(UObject* InObjectToRecord) const
{
	// The attach track recorder can handle actors or scene components, but factory creation is restricted to actors to comply with sequence usage of attachments.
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

	if (!IsValid(ObjectToRecord))
	{
		return false;
	}

	ETakeRecorderAttachRecordBehaviour AttachBehaviour = Host->GetTrackRecorderSettings().AttachRecordBehaviour;
	// The AttachBehaviour should have been resolved prior to calling this function. However, if it has not, we can safe out with false.
	if (!ensure(AttachBehaviour != ETakeRecorderAttachRecordBehaviour::ProjectDefault))
	{
		return false;
	}

	return AttachBehaviour != ETakeRecorderAttachRecordBehaviour::None;
}

void UMovieScene3DAttachTrackRecorder::RecordSampleImpl(const FQualifiedFrameTime& CurrentTime)
{
	const FFrameNumber CurrentFrame = CurrentTime.ConvertTo(MovieScene->GetTickResolution()).FloorToFrame();
	RecordAttachmentAtFrame(CurrentFrame, /* bInIsResume */ false);
}

void UMovieScene3DAttachTrackRecorder::EndCurrentSectionAtFrame(const FFrameNumber& InFrame)
{
	if (!MovieSceneSection.IsValid())
	{
		return;
	}

	// Never move the end backwards, so ending on the frame of the last sample keeps that sample inside the section.
	const FFrameNumber CurrentEndFrame = MovieSceneSection->HasEndFrame()
		? MovieSceneSection->GetExclusiveEndFrame()
		: MovieSceneSection->GetInclusiveStartFrame() + 1;
	const FFrameNumber EndFrame = FMath::Max(InFrame, CurrentEndFrame);
	MovieSceneSection->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(EndFrame));
}

void UMovieScene3DAttachTrackRecorder::RecordAttachmentAtFrame(const FFrameNumber& InFrame, bool bInIsResume)
{
	USceneComponent* SceneComp = GetRecordRootComponent();

	if (!SceneComp && bInIsResume)
	{
		// The object did not come back, so end the held section where the transform track ends its own.
		EndCurrentSectionAtFrame(InFrame);
		MovieSceneSection = nullptr;
		ActorAttachedTo = nullptr;
	}

	if (SceneComp)
	{
		// get attachment and check if the actor we are attached to is being recorded
		FName SocketName;
		FName ComponentName;
		AActor* AttachedToActor = UE::Private::AttachTrackRecorder::GetAttachmentActor(SceneComp, SocketName, ComponentName);

		// We need a target Guid for the parent. If the parent is being recorded, this needs to be the recording binding guid.
		// If it is not being recorded but it already exists within the sequence, then we need to get that guid.
		// If neither of the above is true, we can't record an attachment as the attachment relies on there being a binding.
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

		// The transform track records the new space from InFrame onwards, so a changed attachment ends the current section exclusively at
		// InFrame, and any new section below opens there. Extending it first would leave it applied over a key already recorded in the new
		// space. An unchanged attachment extends the section, including one held across a pause.
		if (MovieSceneSection.IsValid())
		{
			if (bTargetActorChanged)
			{
				EndCurrentSectionAtFrame(InFrame);
			}
			else
			{
				MovieSceneSection->SetEndFrame(InFrame);
			}
		}

		if (Guid.IsValid())
		{
			// create the Section if we haven't already without reusing any existing tracks.
			if (!AttachTrack.IsValid())
			{
				AttachTrack = MovieScene->AddTrack<UMovieScene3DAttachTrack>(ObjectGuid);
			}

			// check if we need a section or if the actor we are attached to has changed
			if (!MovieSceneSection.IsValid() || bTargetActorChanged)
			{
				MovieSceneSection = Cast<UMovieScene3DAttachSection>(AttachTrack->CreateNewSection());
				AttachTrack->UMovieSceneTrack::AddSection(*MovieSceneSection);
				RecordedSections.Add(MovieSceneSection);

				MovieSceneSection->SetIsActive(false);

				MovieSceneSection->AttachSocketName = SocketName;
				MovieSceneSection->AttachComponentName = ComponentName;

				MovieSceneSection->TimecodeSource = MovieScene->GetEarliestTimecodeSource();
				MovieSceneSection->SetRange(TRange<FFrameNumber>(InFrame, InFrame));

				SetCurrentSectionBinding(AttachedToActor);
			}

			ActorAttachedTo = AttachedToActor;
		}
		else
		{
			// no attachment, so end the section recording if we have any
			MovieSceneSection = nullptr;
			// also ensure the cached actor to attach to is null'd out.
			ActorAttachedTo = nullptr;
		}
	}
}

void UMovieScene3DAttachTrackRecorder::FinalizeTrackImpl()
{
	FinalizeActiveSection();

	for (const TWeakObjectPtr<UMovieScene3DAttachSection>& WeakSection : RecordedSections)
	{
		if (UMovieScene3DAttachSection* Section = WeakSection.Get())
		{
			Section->SetIsActive(true);
		}
	}
}

void UMovieScene3DAttachTrackRecorder::CancelTrackImpl()
{
	// The base track recorder has no section of this recorder to remove, as GetMovieSceneSection is not implemented here.
	UMovieScene3DAttachTrack* Track = AttachTrack.Get();
	if (Track)
	{
		for (const TWeakObjectPtr<UMovieScene3DAttachSection>& WeakSection : RecordedSections)
		{
			UMovieScene3DAttachSection* Section = WeakSection.Get();
			if (Section && Track->HasSection(*Section))
			{
				Track->RemoveSection(*Section);
			}
		}
	}

	RecordedSections.Reset();
	MovieSceneSection = nullptr;
}

void UMovieScene3DAttachTrackRecorder::ResumeRecordingImpl(const FTimecode& InResumeTimecode, const FFrameNumber& InResumeFrame)
{
	RecordAttachmentAtFrame(InResumeFrame, /* bInIsResume */ true);
}

bool UMovieScene3DAttachTrackRecorder::HandleTargetReplacedOnResume(UObject* InNewObject)
{
	return ::IsValid(InNewObject) && (InNewObject->IsA<AActor>() || InNewObject->IsA<USceneComponent>());
}

USceneComponent* UMovieScene3DAttachTrackRecorder::GetRecordRootComponent() const
{
	USceneComponent* SceneComp = nullptr;
	if (AActor* Actor = Cast<AActor>(ObjectToRecord.Get()))
	{
		SceneComp = Actor->GetRootComponent();
	}
	else
	{
		SceneComp = Cast<USceneComponent>(ObjectToRecord.Get());
	}

	return SceneComp;
}

void UMovieScene3DAttachTrackRecorder::SetCurrentSectionBinding(AActor* InAttachedToActor)
{
	check(Guid.IsValid());

	if (!MovieSceneSection.IsValid())
	{
		return;
	}

	FMovieSceneSequenceID TargetSequenceID = CachedTargetSequenceID
		? *CachedTargetSequenceID
		: OwningTakeRecorderSource->GetLevelSequenceID(InAttachedToActor);
	FMovieSceneSequenceID ThisSequenceID = OwningTakeRecorderSource->GetSequenceID();

	FMovieSceneObjectBindingID NewBinding = UE::MovieScene::FRelativeObjectBindingID(ThisSequenceID, TargetSequenceID, Guid, OwningTakeRecorderSource->GetRootLevelSequence());
	MovieSceneSection->SetConstraintBindingID(NewBinding);
}

void UMovieScene3DAttachTrackRecorder::FinalizeActiveSection()
{
	USceneComponent* SceneComp = GetRecordRootComponent();
	if (SceneComp)
	{
		FName SocketName;
		FName ComponentName;
		AActor* AttachedToActor = UE::Private::AttachTrackRecorder::GetAttachmentActor(SceneComp, SocketName, ComponentName);
		//note this actor may no longer exist BUT we need to do this in finalize since the compilation only happens there.
		//fix would be to have a way to get the sequence id differently then doing the compilation above
		//or have another way to do cleanup
		if (MovieSceneSection.IsValid() && AttachedToActor)
		{
			if (!Guid.IsValid())
			{
			#if WITH_EDITOR
				const FString ObjectId = SceneComp->GetOwner() != nullptr ? SceneComp->GetOwner()->GetActorLabel() : SceneComp->GetName();
				const FString ParentId = AttachedToActor->GetActorLabel();
			#else // WITH_EDITOR
				const FString ObjectId = SceneComp->GetName();
				const FString ParentId = AttachedToActor->GetName();
			#endif // WITH_EDITOR

				UE_LOGF(LogTemp, Warning, "Could not find binding to attach (%ls) to its parent (%ls), perhaps (%ls) was not recorded?", *ObjectId, *ParentId, *ParentId);
			}
			else
			{
				SetCurrentSectionBinding(AttachedToActor);
			}
		}
	}

	// Null the section so any subsequent resumptions or calls to record will open a new section.
	MovieSceneSection = nullptr;
}
