// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "EditorSubsystem.h"
#include "Sound/SoundClass.h"
#include "UObject/ObjectPtr.h"

#include "AudioRuntimeStateSubsystem.generated.h"

#define UE_API AUDIOEDITOR_API

class USoundMix;

USTRUCT(meta = (PythonType))
struct FAudioActiveSoundMix
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<USoundMix> SoundMix;

	UPROPERTY(meta = (PythonReadOnly))
	bool bIsBaseSoundMix = false;

	UPROPERTY(meta = (PythonReadOnly))
	int32 PushCount = 0;

	// Pushes from passive Sound Mix modifiers on playing Sound Classes.
	UPROPERTY(meta = (PythonReadOnly))
	int32 PassivePushCount = 0;

	// How much of the mix is applied: 0 during its initial delay, rising to 1 over its fade-in and falling back over its fade-out.
	UPROPERTY(meta = (PythonReadOnly))
	float FadeAmount = 0.0f;
};

// Read-back of what the running audio engine is doing, for scripts to verify their own changes.
UCLASS(MinimalAPI)
class UAudioRuntimeStateSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	// Sound Mixes applied on the audio device of WorldContextObject's world, including the base mix. A pushed mix is listed
	// straight away; FadeAmount updates as the editor ticks. Editor only: raises if audio has its own thread, or if the world
	// doesn't play audio.
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Sound Mix")
	UE_API TArray<FAudioActiveSoundMix> GetActiveSoundMixes(const UObject* WorldContextObject) const;

	// SoundClass's properties as playback uses them, with its parent classes and every applied Sound Mix folded in. Updated
	// as the editor ticks, so a mix pushed in the same script isn't reflected yet. Raises like GetActiveSoundMixes, and if
	// SoundClass hasn't been loaded or edited since it was created, so the audio device doesn't know it.
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Sound Class")
	UE_API FSoundClassProperties GetSoundClassCurrentProperties(const UObject* WorldContextObject, USoundClass* SoundClass) const;
};

#undef UE_API
