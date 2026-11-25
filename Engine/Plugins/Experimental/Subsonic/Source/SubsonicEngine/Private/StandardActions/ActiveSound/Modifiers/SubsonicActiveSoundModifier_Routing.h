// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Sound/SoundModulationDestination.h"
#include "StandardActions/ActiveSound/SubsonicActiveSoundModifierBase.h"

#include "SubsonicActiveSoundModifier_Routing.generated.h"


// Forward Declarations
class USoundAttenuation;
class USoundConcurrency;
class USoundModulatorBase;


namespace UE::Subsonic
{
	USTRUCT(MinimalAPI, DisplayName = "Set Attenuation")
	struct FSubsonicEventAction_ActiveSoundModifier_SetAttenuation : public FSubsonicEventAction_ActiveSoundModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModifier_SetAttenuation() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const override;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TObjectPtr<USoundAttenuation> Attenuation;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Concurrency")
	struct FSubsonicEventAction_ActiveSoundModifier_SetConcurrency : public FSubsonicEventAction_ActiveSoundModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModifier_SetConcurrency() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const override;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TSet<TObjectPtr<USoundConcurrency>> Concurrency;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Modulation Routing")
	struct FSubsonicEventAction_ActiveSoundModifier_SetModulationRouting : public FSubsonicEventAction_ActiveSoundModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModifier_SetModulationRouting() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, FSubsonicActiveSoundInstance& ActiveSound, const FActiveSoundModifierContext& InContext) const override;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TSet<TObjectPtr<USoundModulatorBase>> Modulators;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		EModulationDestination Destination = EModulationDestination::Volume;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		EModulationRouting RoutingMethod = EModulationRouting::Inherit;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Attenuation")
	struct FSubsonicEventAction_ActiveSoundSetAttenuation : public FSubsonicEventAction_ActiveSoundModifierActionBase
	{
		GENERATED_BODY()

	public:
#if WITH_EDITOR
		virtual const FSlateBrush* GetEditorIcon() const override;
		virtual FText GetHeaderFormat() const override;
#endif // WITH_EDITOR

		virtual const FSubsonicEventAction_ActiveSoundModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_ActiveSoundModifier_SetAttenuation Modifier;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Concurrency")
	struct FSubsonicEventAction_ActiveSoundSetConcurrency : public FSubsonicEventAction_ActiveSoundModifierActionBase
	{
		GENERATED_BODY()

	public:
#if WITH_EDITOR
		virtual const FSlateBrush* GetEditorIcon() const override;
		virtual FText GetHeaderFormat() const override;
#endif // WITH_EDITOR

		virtual const FSubsonicEventAction_ActiveSoundModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_ActiveSoundModifier_SetConcurrency Modifier;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Modulation Routing", meta = (Category = "Modulation"))
	struct FSubsonicEventAction_ActiveSoundSetModulationRouting : public FSubsonicEventAction_ActiveSoundModifierActionBase
	{
		GENERATED_BODY()

	public:
#if WITH_EDITOR
		virtual FText GetHeaderFormat() const override;
#endif // WITH_EDITOR

		virtual const FSubsonicEventAction_ActiveSoundModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_ActiveSoundModifier_SetModulationRouting Modifier;
	};
} // namespace UE::Subsonic
