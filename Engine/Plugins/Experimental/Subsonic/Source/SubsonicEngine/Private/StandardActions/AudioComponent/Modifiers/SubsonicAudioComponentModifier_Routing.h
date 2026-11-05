// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Sound/SoundModulationDestination.h"
#include "StandardActions/AudioComponent/SubsonicAudioComponentModifierBase.h"

#include "SubsonicAudioComponentModifier_Routing.generated.h"


// Forward Declarations
class UAudioComponent;
class USoundAttenuation;
class USoundConcurrency;
class USoundModulatorBase;


namespace UE::Subsonic
{
	USTRUCT(MinimalAPI, DisplayName = "Set Attenuation")
	struct FSubsonicEventAction_AudioComponentModifier_SetAttenuation : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_SetAttenuation() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const override;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TObjectPtr<USoundAttenuation> Attenuation;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Concurrency")
	struct FSubsonicEventAction_AudioComponentModifier_SetConcurrency : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_SetConcurrency() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const override;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TSet<TObjectPtr<USoundConcurrency>> Concurrency;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Modulation Routing")
	struct FSubsonicEventAction_AudioComponentModifier_SetModulationRouting : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_SetModulationRouting() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, UAudioComponent& AudioComponent, const FAudioComponentModifierContext& InContext) const override;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TSet<TObjectPtr<USoundModulatorBase>> Modulators;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		EModulationDestination Destination = EModulationDestination::Volume;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		EModulationRouting RoutingMethod = EModulationRouting::Inherit;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Attenuation")
	struct FSubsonicEventAction_AudioComponentSetAttenuation : public FSubsonicEventAction_AudioComponentModifierActionBase
	{
		GENERATED_BODY()

	public:
#if WITH_EDITOR
		virtual const FSlateBrush* GetEditorIcon() const override;
		virtual FText GetHeaderFormat() const override;
#endif // WITH_EDITOR

		virtual const FSubsonicEventAction_AudioComponentModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_AudioComponentModifier_SetAttenuation Modifier;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Concurrency")
	struct FSubsonicEventAction_AudioComponentSetConcurrency : public FSubsonicEventAction_AudioComponentModifierActionBase
	{
		GENERATED_BODY()

	public:
#if WITH_EDITOR
		virtual const FSlateBrush* GetEditorIcon() const override;
		virtual FText GetHeaderFormat() const override;
#endif // WITH_EDITOR

		virtual const FSubsonicEventAction_AudioComponentModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_AudioComponentModifier_SetConcurrency Modifier;
	};

	USTRUCT(MinimalAPI, DisplayName = "Set Modulation Routing", meta = (Category = "Modulation"))
	struct FSubsonicEventAction_AudioComponentSetModulationRouting : public FSubsonicEventAction_AudioComponentModifierActionBase
	{
		GENERATED_BODY()

	public:
#if WITH_EDITOR
		virtual FText GetHeaderFormat() const override;
#endif // WITH_EDITOR

		virtual const FSubsonicEventAction_AudioComponentModifierBase* GetModifier() const override { return &Modifier; }

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventAction_AudioComponentModifier_SetModulationRouting Modifier;
	};
} // namespace UE::Subsonic
