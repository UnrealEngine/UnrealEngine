// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "StandardActions/ActiveSound/SubsonicActiveSoundModifierBase.h"

#include "SubsonicActiveSoundModifier_Content.generated.h"


// Forward Declarations
class USoundBase;


namespace UE::Subsonic
{
	USTRUCT(MinimalAPI, DisplayName = "Set Sound")
	struct FSubsonicEventAction_ActiveSoundModifier_SetSound : public FSubsonicEventAction_ActiveSoundModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModifier_SetSound() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const override;

		// Sound to play.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TObjectPtr<USoundBase> Sound;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Sound")
	struct FSubsonicEventAction_ActiveSoundSetSound : public FSubsonicEventAction_ActiveSoundModifierActionBase
	{
		GENERATED_BODY()

	public:
#if WITH_EDITOR
		virtual FText GetHeaderFormat() const override;
#endif // WITH_EDITOR

		virtual const FSubsonicEventAction_ActiveSoundModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_ActiveSoundModifier_SetSound Modifier;
	};
} // namespace UE::Subsonic
