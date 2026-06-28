// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#if WITH_EDITOR

class AActor;

// Editor-side actor-editor-context operations callable from the runtime Engine module.
class IEditorActorEditorContextProvider
{
public:
	virtual ~IEditorActorEditorContextProvider() = default;

	virtual void InitializeContextFromActor(AActor* Actor) = 0;
	virtual void PopContext() = 0;
	virtual void PushContext(bool bDuplicateContext = false) = 0;
};

extern ENGINE_API IEditorActorEditorContextProvider* GEditorActorEditorContextProvider;

#endif // WITH_EDITOR
