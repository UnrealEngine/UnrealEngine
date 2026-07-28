// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "StandardActions/AudioComponent/SubsonicAudioComponentModifierBase.h"
#include "SubsonicGeneratorSourceParameterStore.h"

#include "SubsonicAudioComponentModifier_Parameters.generated.h"


// Forward Declarations
class UAudioComponent;


namespace UE::Subsonic
{
	// Applies parameters to the addressed audio component's live sound. Built-in controls the sound does
	// not consume are applied natively to the component; the rest are forwarded to the sound.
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
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (HiddenSourceParameters = "FadeOutTime"))
		FGeneratorSourceParameterStore SourceParameters;
	};

	// Applies parameters to the addressed audio component's live sound. Built-in controls the sound does
	// not consume are applied natively to the component; the rest are forwarded to the sound.
	USTRUCT(MinimalAPI, DisplayName = "Set Parameters")
	struct FSubsonicEventAction_AudioComponentSetParameters : public FSubsonicEventAction_AudioComponentModifierActionBase
	{
		GENERATED_BODY()

	public:
		virtual const FSubsonicEventAction_AudioComponentModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_AudioComponentModifier_SetParameters Modifier;
	};
} // namespace UE::Subsonic
