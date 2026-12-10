// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Registration entry points for the UnrealEd-side editor-provider implementations.
// Called from UEditorEngine::Init / InitEditor / PreExit.

void RegisterUnrealEdEditorProviders();
void UnregisterUnrealEdEditorProviders();
