// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"
#include "Templates/SubclassOf.h"

#include "SoundCueTemplateEditorSubsystem.generated.h"

#define UE_API SOUNDCUETEMPLATESEDITOR_API

class USoundCueTemplate;

/** Scriptable Sound Cue Template creation. Set a template's properties with set_editor_property; the template rebuilds its graph on each change. */
UCLASS(MinimalAPI)
class USoundCueTemplateEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/** Returns every Sound Cue Template class that can be created, as offered by the Content Browser. */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|SoundCueTemplate")
	UE_API TArray<UClass*> GetSoundCueTemplateClasses();

	/** Creates a Sound Cue Template of TemplateClass at PackagePath/AssetName, the same way the Content Browser does. PackagePath may be a virtual path. */
	UFUNCTION(meta = (PythonCallable), Category = "Audio|SoundCueTemplate")
	UE_API USoundCueTemplate* CreateSoundCueTemplate(const FString& PackagePath, const FString& AssetName, TSubclassOf<USoundCueTemplate> TemplateClass);
};

#undef UE_API
