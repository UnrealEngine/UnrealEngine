// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "StandardActions/ActiveSound/SubsonicActiveSoundModifierBase.h"
#include "SubsonicGeneratorSourceParameterStore.h"

#include "SubsonicActiveSoundModifier_Parameters.generated.h"


// Forward Declarations


namespace UE::Subsonic
{
	// Sets parameters on the playing sound.
	USTRUCT(MinimalAPI, DisplayName = "Set Parameters")
	struct FSubsonicEventAction_ActiveSoundModifier_SetParameters : public FSubsonicEventAction_ActiveSoundModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModifier_SetParameters() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const override;

		// If true, resets parameters not provided. If false, leaves unlisted parameters as set prior to action execution.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		bool bResetParameters = false;

		// Parameters to apply.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (HiddenSourceParameters = "ReleaseTime"))
		FGeneratorSourceParameterStore SourceParameters;
	};

	// Sets parameters on the sound playing under a name.
	USTRUCT(MinimalAPI, DisplayName = "Set Parameters")
	struct FSubsonicEventAction_ActiveSoundSetParameters : public FSubsonicEventAction_ActiveSoundModifierActionBase
	{
		GENERATED_BODY()

	public:
#if WITH_EDITOR
		virtual FText GetHeaderFormat() const override;
#endif // WITH_EDITOR

		virtual const FSubsonicEventAction_ActiveSoundModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_ActiveSoundModifier_SetParameters Modifier;
	};
} // namespace UE::Subsonic
