// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "StandardActions/AudioComponent/SubsonicAudioComponentModifierBase.h"
#include "SubsonicGeneratorSourceParameterStore.h"

#include "SubsonicAudioComponentModifier_Parameters.generated.h"


// Forward Declarations
class UAudioComponent;


namespace UE::Subsonic
{
	// Modify parameters on the given sound.  If the sound provided is different than the currently executing
	// sound, sets the sound to the provided sound and caches provided default parameters for the next playback.
	USTRUCT(MinimalAPI, DisplayName = "Set Parameters")
	struct FSubsonicEventAction_AudioComponentModifier_SetParameters : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_SetParameters() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const override;

		// If true, resets parameters not provided. If false, leaves unlisted parameters as set prior to action execution.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		bool bResetParameters = false;

		// Parameters to apply.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (HiddenSourceParameters = "ReleaseTime"))
		FGeneratorSourceParameterStore SourceParameters;
	};

	// Modify parameters on the given sound.  If the sound provided is different than the currently executing
	// sound, sets the sound to the provided sound and caches provided default parameters for the next playback.
	USTRUCT(MinimalAPI, DisplayName = "Set Parameters")
	struct FSubsonicEventAction_AudioComponentSetParameters : public FSubsonicEventAction_AudioComponentModifierActionBase
	{
		GENERATED_BODY()

	public:
#if WITH_EDITOR
		virtual FText GetHeaderFormat() const override;
#endif // WITH_EDITOR

		virtual const FSubsonicEventAction_AudioComponentModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_AudioComponentModifier_SetParameters Modifier;
	};
} // namespace UE::Subsonic
