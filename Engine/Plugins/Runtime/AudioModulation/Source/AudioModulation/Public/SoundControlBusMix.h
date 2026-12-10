// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "IAudioModulation.h"
#include "SoundModulationValue.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UnrealType.h"

#include "SoundControlBusMix.generated.h"

#define UE_API AUDIOMODULATION_API

// Forward Declarations
class USoundControlBus;


USTRUCT(BlueprintType)
struct FSoundControlBusMixStage
{
	GENERATED_USTRUCT_BODY()

	UE_API FSoundControlBusMixStage();
	UE_API FSoundControlBusMixStage(USoundControlBus* InBus, const float TargetValue);

	/* Bus controlled by the mix stage. */
	UPROPERTY(EditAnywhere, Category = Stage, BlueprintReadWrite)
	TObjectPtr<USoundControlBus> Bus;

	/* Value mix is set to. */
	UPROPERTY(EditAnywhere, Category = Stage, BlueprintReadWrite)
	FSoundModulationMixValue Value;
};

UCLASS(config = Engine, autoexpandcategories = (Stage, Mix), editinlinenew, BlueprintType, MinimalAPI, meta = (PrioritizeCategories = "Mix Config Stages"))
class USoundControlBusMix : public UObject
{
	GENERATED_UCLASS_BODY()

protected:
	// Loads the mix from the provided profile index
	UFUNCTION(Category = Mix, meta = (CallInEditor = "true", DisplayPriority = "50"))
	void LoadMixFromProfile();

	// Saves the mix to the provided profile index
	UFUNCTION(Category = Mix, meta = (CallInEditor = "true", DisplayPriority = "60"))
	void SaveMixToProfile();

	// Activates this mix in all active worlds.
	UFUNCTION(Category = Mix, meta = (CallInEditor = "true", DisplayPriority = "10"))
	void ActivateMix();

	// Deactivates this mix in all active worlds. The mix is fully deactivated once all stages have finished their release times.
	UFUNCTION(Category = Mix, meta = (CallInEditor = "true", DisplayPriority = "20"))
	void DeactivateMix();

	// Deactivates all mixes in all active worlds
	UFUNCTION(Category = Mix, meta = (CallInEditor = "true", DisplayPriority = "30"))
	void DeactivateAllMixes();

public:
	UPROPERTY(EditAnywhere, Transient, Category = Config, meta = (DisplayPriority = "30"))
	uint32 ProfileIndex = 0;

	// If true, bypasses the mix from being mixed into its control buses (mix remains active and computed, including its Duration timer).
	UPROPERTY(EditAnywhere, Category = Config, meta = (DisplayPriority = "5"), BlueprintReadWrite)
	bool bBypass = false;

	// Once activated, the mix will start a timer for the given duration (seconds).
	// When the timer ends, the mix will be deactivated.
	// As a result, the attack time is included in this duration, but not the release time.
	// When set to 0, the mix is activated and then immediately deactivated.
	// If less than 0, the mix will remain activated until manually deactivated.
	UPROPERTY(EditAnywhere, Category = Config, meta = (DisplayPriority = "10"), BlueprintReadOnly)
	double Duration = -1.0;

	// If a Mix is already active and you activate it again, one of two things will happen:
	// If set to true, the stages will all go back to their default values and the mix will activate again,
	// allowing the attack to trigger again.
	// If set to false, calling activate will only reset the timer to deactivate (based on the Duration value).
	UPROPERTY(EditAnywhere, Category = Config, meta = (DisplayPriority = "20"), BlueprintReadOnly)
	bool bRetriggerOnActivation = false;
	
	virtual void BeginDestroy() override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& InPropertyChangedEvent) override;
	virtual void OnPropertyChanged(FProperty* Property, EPropertyChangeType::Type ChangeType);

#if ENABLE_AUDIO_DEBUG
	// Debug solo and mute audition this mix in all active worlds without changing it.
	// Consistent with Audio Debugger's sound solo & mute, while any mix is soloed every other mix is muted.
	// Only applied on audio devices where the mix is active or releasing after being deactivated.
	UE_API void SetDebugSoloed(bool bInSoloed);
	UE_API void SetDebugMuted(bool bInMuted);
	UE_API bool IsDebugSoloed() const;

	// Whether the mix is debug muted, either explicitly or by another mix being soloed
	UE_API bool IsDebugMuted() const;

	// Whether the mix is explicitly debug muted (set by SetDebugMuted), regardless of solos
	UE_API bool IsDebugExplicitlyMuted() const;

	// Whether the mix can be debug soloed or muted on any audio device, i.e. it hasn't stopped (it's active, or releasing after being deactivated)
	UE_API bool CanSetDebugSoloMute() const;
#endif // ENABLE_AUDIO_DEBUG

	// Deactivates this mix on the audio devices its editor buttons activated it on.
	UE_API void DeactivateIfActivatedInEditor();

	// Stops tracking an editor button activation on the given audio device when this mix is activated there from elsewhere.
	void OnActivatedOnDevice(Audio::FDeviceId InDeviceId) const;
#endif // WITH_EDITOR

	/* Array of stages controlled by mix. */
	UPROPERTY(EditAnywhere, Category = Stages, BlueprintReadOnly)
	TArray<FSoundControlBusMixStage> MixStages;
};

#undef UE_API
