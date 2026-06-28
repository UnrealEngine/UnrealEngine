// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "ActorEditorContext/ScopedActorEditorContextFromActor.h"
#include "Editor/IEditorActorEditorContextProvider.h"

FScopedActorEditorContextFromActor::FScopedActorEditorContextFromActor(AActor* InActor)
{
	IEditorActorEditorContextProvider* Provider = GEditorActorEditorContextProvider;
	Provider->PushContext();
	Provider->InitializeContextFromActor(InActor);
}

FScopedActorEditorContextFromActor::~FScopedActorEditorContextFromActor()
{
	GEditorActorEditorContextProvider->PopContext();
}

#endif