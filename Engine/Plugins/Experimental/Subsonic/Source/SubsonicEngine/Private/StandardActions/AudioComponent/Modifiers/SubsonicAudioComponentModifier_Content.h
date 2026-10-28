// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "StandardActions/AudioComponent/SubsonicAudioComponentModifierBase.h"

#include "SubsonicAudioComponentModifier_Content.generated.h"


// Forward Declarations
class UAudioComponent;
class USoundBase;


namespace UE::Subsonic
{
	USTRUCT(MinimalAPI, DisplayName = "Set Sound")
	struct FSubsonicEventAction_AudioComponentModifier_SetSound : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_SetSound() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const override;

		// Sound to play.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TObjectPtr<USoundBase> Sound;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Sound")
	struct FSubsonicEventAction_AudioComponentSetSound : public FSubsonicEventAction_AudioComponentModifierActionBase
	{
		GENERATED_BODY()

	public:
#if WITH_EDITOR
		virtual FText GetHeaderFormat() const override;
#endif // WITH_EDITOR

		virtual const FSubsonicEventAction_AudioComponentModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_AudioComponentModifier_SetSound Modifier;
	};
} // namespace UE::Subsonic
