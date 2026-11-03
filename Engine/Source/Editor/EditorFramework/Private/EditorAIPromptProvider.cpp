// Copyright Epic Games, Inc. All Rights Reserved.

#include "IEditorAIPromptProvider.h"

IEditorAIPromptProvider* IEditorAIPromptProvider::RegisteredProvider = nullptr;

void IEditorAIPromptProvider::Register(IEditorAIPromptProvider* InProvider)
{
	if (ensure(RegisteredProvider == nullptr))
	{
		RegisteredProvider = InProvider;
	}
}

void IEditorAIPromptProvider::Unregister(IEditorAIPromptProvider* InProvider)
{
	if (ensure(RegisteredProvider == InProvider))
	{
		RegisteredProvider = nullptr;
	}
}

IEditorAIPromptProvider* IEditorAIPromptProvider::Get()
{
	return RegisteredProvider;
}
