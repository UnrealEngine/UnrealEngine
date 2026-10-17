// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneBindingEventReceiverInterface.h"
#include "MovieSceneObjectBindingID.h"

void IMovieSceneBindingEventReceiverInterface::OnObjectBoundBySequencer_Implementation(UMovieSceneSequencePlayer* Player, FMovieSceneObjectBindingID BindingID)
{
}

void IMovieSceneBindingEventReceiverInterface::OnObjectUnboundBySequencer_Implementation(UMovieSceneSequencePlayer* Player, FMovieSceneObjectBindingID BindingID)
{
}
