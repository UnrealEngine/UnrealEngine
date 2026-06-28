// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Registration entry points for the UnrealEd-side editor-provider implementations.
// Called from UEditorEngine::Init / InitEditor / PreExit.

void RegisterUnrealEdEditorProviders();
void UnregisterUnrealEdEditorProviders();
