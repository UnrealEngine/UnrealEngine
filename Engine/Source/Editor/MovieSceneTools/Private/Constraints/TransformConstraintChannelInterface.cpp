// Copyright Epic Games, Inc. All Rights Reserved.

#include "Constraints/TransformConstraintChannelInterface.h"

#include "ConstraintChannel.h"
#include "ISequencerModule.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "Sections/MovieSceneConstrainedSection.h"
#include "Sections/MovieSceneSubSection.h"
#include "Tracks/MovieSceneSubTrack.h"

ITransformConstraintChannelInterface::ITransformConstraintChannelInterface()
{
	Initialize();
}

ITransformConstraintChannelInterface::~ITransformConstraintChannelInterface()
{
	Shutdown();
}

void ITransformConstraintChannelInterface::Initialize()
{
	ISequencerModule& SequencerModule = FModuleManager::Get().LoadModuleChecked<ISequencerModule>("Sequencer");
	SequencerCreatedHandle = SequencerModule.RegisterOnSequencerCreated(
		FOnSequencerCreated::FDelegate::CreateRaw(this, &ITransformConstraintChannelInterface::OnSequencerCreated));
}

void ITransformConstraintChannelInterface::Shutdown()
{
	for (const TWeakPtr<ISequencer>& Sequencer : Sequencers)
	{
		if (Sequencer.IsValid())
		{
			Sequencer.Pin()->OnCloseEvent().RemoveAll(this);
		}
	}
	Sequencers.Reset();
	
	if (ISequencerModule* SequencerModulePtr = FModuleManager::Get().GetModulePtr<ISequencerModule>("Sequencer"))
	{
		if (SequencerCreatedHandle.IsValid())
		{
			SequencerModulePtr->UnregisterOnSequencerCreated(SequencerCreatedHandle);
		}
	}
	SequencerCreatedHandle.Reset();
}

void ITransformConstraintChannelInterface::OnSequencerCreated(TSharedRef<ISequencer> InSequencer)
{
	Sequencers.Add(TWeakPtr<ISequencer>(InSequencer));
	InSequencer->OnCloseEvent().AddRaw(this, &ITransformConstraintChannelInterface::OnSequencerClosed);
}

//we changed this so that it will always return true
bool ITransformConstraintChannelInterface::CanAddKey(FMovieSceneConstraintChannel& ActiveChannel, const FFrameNumber& InTime, bool& ActiveValue)
{
	TMovieSceneChannelData<bool> ChannelData = ActiveChannel.GetData();
	const TArrayView<const FFrameNumber> Times = ChannelData.GetTimes();
	if (Times.IsEmpty())
	{
		ActiveValue = true;
		return true;
	}
	ActiveChannel.Evaluate(InTime, ActiveValue);
	ActiveValue = !ActiveValue;
	const int32 Index = Times.Find(InTime);
	const int32 NextTimeIndex = Algo::UpperBound(Times, InTime);
	//have key at that time so need to delete it
	auto DeleteNextKey = [&ActiveChannel, ActiveValue, &Times, Index,NextTimeIndex]()
	{
		TMovieSceneChannelData<bool> ChannelData = ActiveChannel.GetData();
		//if has same value then delete the next
		if (NextTimeIndex != Index && Times.IsValidIndex(NextTimeIndex))
		{
			bool NextValue = false;
			ActiveChannel.Evaluate(Times[NextTimeIndex], NextValue);
			if (NextValue == ActiveValue)
			{
				//same value so delete
				ChannelData.RemoveKey(NextTimeIndex);
			}
		}
	};
	if (Index != INDEX_NONE)
	{
		DeleteNextKey();
		//delete key will add it later
		ChannelData.RemoveKey(Index);
		//if last key then we won't add any more keys
		if (Index == (Times.Num() - 1))
		{
			return false;
		}
	}
	//if has same value then delete the next
	else if (Times.IsValidIndex(NextTimeIndex))
	{
		DeleteNextKey();
	}
	
	return true;
}

void ITransformConstraintChannelInterface::OnSequencerClosed(TSharedRef<ISequencer> InSequencer)
{
	UWorld* World = [InSequencer]() -> UWorld*
	{
		if (const TSharedPtr<const UE::MovieScene::FSharedPlaybackState> SharedPlaybackState = InSequencer->FindSharedPlaybackState())
		{
			if (UObject* PlaybackContext = SharedPlaybackState->GetPlaybackContext())
			{
				return PlaybackContext->GetWorld();	
			}
		}
		return nullptr;
	}();

	if (World)
	{
		UMovieSceneSequence* RootSceneSequence = InSequencer->GetRootMovieSceneSequence();
		if (const UMovieScene* RootMovieScene = RootSceneSequence ? RootSceneSequence->GetMovieScene() : nullptr)
		{
			UnregisterMovieScene(RootMovieScene, World);
		}
	}
	
	InSequencer->OnCloseEvent().RemoveAll(this);
	Sequencers.Remove(InSequencer);
}

void ITransformConstraintChannelInterface::UnregisterMovieScene(const UMovieScene* InMovieScene, UWorld* InWorld)
{
	if (!InMovieScene)
	{
		return;
	}
	
	for (UMovieSceneTrack* Track: InMovieScene->GetTracks())
	{
		UnregisterTrack(Track, InWorld);
	}
	
	for (const FMovieSceneBinding& Binding: InMovieScene->GetBindings())
	{
		for (UMovieSceneTrack* Track: Binding.GetTracks())
		{
			UnregisterTrack(Track, InWorld);	
		}
	}
}

void ITransformConstraintChannelInterface::UnregisterTrack(UMovieSceneTrack* InTrack, UWorld* InWorld)
{
	if (UMovieSceneSubTrack* SubTrack = Cast<UMovieSceneSubTrack>(InTrack))
	{
		for (const UMovieSceneSection* Section: SubTrack->GetAllSections())
		{
			if (const UMovieSceneSubSection* SubSection = Cast<UMovieSceneSubSection>(Section))
			{
				const UMovieSceneSequence* SubSequence = SubSection->GetSequence();
				if (const UMovieScene* SubMovieScene = SubSequence ? SubSequence->GetMovieScene() : nullptr)
				{
					UnregisterMovieScene(SubMovieScene, InWorld);
				}
			}
		}
	}
}

void ITransformConstraintChannelInterface::UnregisterConstraints(IMovieSceneConstrainedSection* InSection, UWorld* InWorld)
{
	if (!InSection || !InWorld)
	{
		return;
	}

	const TArray<FConstraintAndActiveChannel> Constraints = InSection->GetConstraintsChannels();
	if (Constraints.IsEmpty())
	{
		return;
	}

	FConstraintsManagerController& Controller = FConstraintsManagerController::Get(InWorld);
	for (const FConstraintAndActiveChannel& ConstraintAndActiveChannel : Constraints)
	{
		if (UTickableConstraint* Constraint = ConstraintAndActiveChannel.GetConstraint())
		{
			Controller.UnregisterConstraint(Constraint);
		}
	}		
}

FConstraintChannelInterfaceRegistry& FConstraintChannelInterfaceRegistry::Get()
{
	static FConstraintChannelInterfaceRegistry Singleton;
	return Singleton;
}

ITransformConstraintChannelInterface* FConstraintChannelInterfaceRegistry::FindConstraintChannelInterface(const UClass* InClass) const
{
	const TUniquePtr<ITransformConstraintChannelInterface>* Interface = HandleToInterfaceMap.Find(InClass);
	ensureMsgf(Interface, TEXT("No constraint channel interface found for class %s. Did you call RegisterConstraintChannelInterface<> for that class?"), *InClass->GetName());
	return Interface ? Interface->Get() : nullptr;
}