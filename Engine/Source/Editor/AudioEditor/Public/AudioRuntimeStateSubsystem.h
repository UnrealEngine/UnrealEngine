// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "EditorSubsystem.h"
#include "Sound/ReverbSettings.h"
#include "Sound/SoundClass.h"
#include "UObject/ObjectPtr.h"

#include "AudioRuntimeStateSubsystem.generated.h"

#define UE_API AUDIOEDITOR_API

class AAudioVolume;
class USoundEffectSubmixPreset;
class USoundMix;
class USoundSubmix;

// A Reverb Effect activated through GameplayStatics.activate_reverb_effect.
USTRUCT(meta = (PythonType))
struct FAudioActivatedReverb
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FName Tag;

	UPROPERTY(meta = (PythonReadOnly))
	float Priority = 0.0f;

	UPROPERTY(meta = (PythonReadOnly))
	FReverbSettings ReverbSettings;
};

USTRUCT(meta = (PythonType))
struct FAudioVolumeReverb
{
	GENERATED_BODY()

	// None when no enabled Audio Volume holds a listener; ReverbSettings are then the world's defaults. ReverbSettings are
	// the volume's own, so with bApplyReverb off the device plays the world's default reverb instead.
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<AAudioVolume> AudioVolume;

	UPROPERTY(meta = (PythonReadOnly))
	float Priority = 0.0f;

	UPROPERTY(meta = (PythonReadOnly))
	FReverbSettings ReverbSettings;
};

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

USTRUCT(meta = (PythonType))
struct FAudioSubmixEffectChain
{
	GENERATED_BODY()

	// The chain playing on the submix, or fading in after a change. Removed effects and presets the user can't open are
	// left out, so indices here don't match the indices AudioMixerLibrary's effect functions take.
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<USoundEffectSubmixPreset>> EffectChain;

	// True while a chain from AudioMixerLibrary.set_submix_effect_chain_override replaces the submix's own.
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsOverrideActive = false;
};

// A scale set with a fade time, such as GameplayStatics.set_global_pitch_modulation's.
USTRUCT(meta = (PythonType))
struct FAudioFadingScale
{
	GENERATED_BODY()

	// The scale playback uses now. Moves towards TargetValue as the audio device updates.
	UPROPERTY(meta = (PythonReadOnly))
	float Value = 1.0f;

	UPROPERTY(meta = (PythonReadOnly))
	float TargetValue = 1.0f;
};

// The scales GameplayStatics.set_global_listener_focus_parameters sets, after it clamps them to zero or more.
USTRUCT(meta = (PythonType))
struct FAudioListenerFocusScales
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	float FocusAzimuthScale = 1.0f;

	UPROPERTY(meta = (PythonReadOnly))
	float NonFocusAzimuthScale = 1.0f;

	UPROPERTY(meta = (PythonReadOnly))
	float FocusDistanceScale = 1.0f;

	UPROPERTY(meta = (PythonReadOnly))
	float NonFocusDistanceScale = 1.0f;

	UPROPERTY(meta = (PythonReadOnly))
	float FocusVolumeScale = 1.0f;

	UPROPERTY(meta = (PythonReadOnly))
	float NonFocusVolumeScale = 1.0f;

	UPROPERTY(meta = (PythonReadOnly))
	float FocusPriorityScale = 1.0f;

	UPROPERTY(meta = (PythonReadOnly))
	float NonFocusPriorityScale = 1.0f;
};

// Read-back of what the running audio engine is doing, for scripts to verify their own changes.
UCLASS(MinimalAPI)
class UAudioRuntimeStateSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	// Reverb Effects activated by tag on the audio device of WorldContextObject's world, highest priority first. The device
	// applies the first unless the listener's Audio Volume applies reverb at equal or higher priority. Effects the user can't
	// open are None.
	// Raises like GetActiveSoundMixes.
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Reverb")
	UE_API TArray<FAudioActivatedReverb> GetActivatedReverbEffects(const UObject* WorldContextObject) const;

	// The highest priority enabled Audio Volume holding a listener in WorldContextObject's world, and its reverb. A Reverb
	// Effect the user can't open is None. Raises like GetActiveSoundMixes, and if the world has no listener.
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Reverb")
	UE_API FAudioVolumeReverb GetListenerAudioVolumeReverb(const UObject* WorldContextObject) const;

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

	// Submix's effect chain as the audio device of WorldContextObject's world runs it. Changes to the chain apply when the
	// device next renders: a few milliseconds later on a realtime device, but only as the editor ticks on a non-realtime or
	// deterministic one, so read back a change in a later tick rather than in the script that made it. Raises like
	// GetActiveSoundMixes, and if the audio device hasn't registered Submix.
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Effects")
	UE_API FAudioSubmixEffectChain GetSubmixEffectChain(const UObject* WorldContextObject, USoundSubmix* Submix) const;

	// The pitch scale GameplayStatics.set_global_pitch_modulation applies to every sound. A fade only moves while the game
	// ticks, so outside PIE it stalls unless Real Time Audio is on. Raises like GetActiveSoundMixes.
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Pitch")
	UE_API FAudioFadingScale GetGlobalPitchModulation(const UObject* WorldContextObject) const;

	// SoundClass's attenuation distance scale: its authored AttenuationDistanceScale until
	// GameplayStatics.set_sound_class_distance_scale changes it, and again once the class is edited. Sound Mixes don't affect it, so it's apart from
	// GetSoundClassCurrentProperties. Raises like GetSoundClassCurrentProperties.
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Sound Class")
	UE_API FAudioFadingScale GetSoundClassDistanceScale(const UObject* WorldContextObject, USoundClass* SoundClass) const;

	// The focus scales GameplayStatics.set_global_listener_focus_parameters applies on top of every attenuation's own.
	// Raises like GetActiveSoundMixes.
	UFUNCTION(meta = (PythonCallable), Category = "Audio|Attenuation")
	UE_API FAudioListenerFocusScales GetGlobalListenerFocusParameters(const UObject* WorldContextObject) const;
};

#undef UE_API
