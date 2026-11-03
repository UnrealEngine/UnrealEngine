// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"

#include "AudioAssetEditorSubsystem.generated.h"

#define UE_API AUDIOEDITOR_API

class USoundSubmixBase;

/** Scriptable editing of mix routing assets. Edits apply the same rules as the asset's own editor. */
UCLASS(MinimalAPI)
class UAudioAssetEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Routes Submix into NewParent, removing it from its previous parent. Pass None to disconnect it.
	 * Raises wherever the Submix editor would refuse the same connection: Submix is an endpoint or dynamic,
	 * the link would form a loop, or the two soundfield formats are incompatible.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Submix")
	UE_API void SetSubmixParent(USoundSubmixBase* Submix, USoundSubmixBase* NewParent);
};

#undef UE_API
