// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreEventSubscribers/AudioComponentEventSubscriber.h"
#include "Misc/CoreMiscDefines.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundConcurrency.h"
#include "Sound/SoundModulationDestination.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"

#include "SubsonicAction_AudioComponent.generated.h"


// Forward Declarations
class UAudioComponent;
class USoundConcurrency;
class USoundModulatorBase;

struct FSubsonicEventAction_AudioComponentModifierBase;


namespace UE::Subsonic
{
	UENUM(BlueprintType)
	enum class ESubsonicAudioComponentAccess : uint8
	{
		// Adds new component, releasing any existing component.
		// Stops existing component if sound is not one-shot.
		Add,

		// Finds existing component, or creates a new one.
		FindOrAdd,

		// Ignore request and if component doesn't already exist.
		Find
	};

	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Modify Audio Component")
	struct FSubsonicEventAction_AudioComponentModify : public FSubsonicEventActionBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModify() = default;

		virtual void Execute(const FSubsonicExecutor& InExecutor, const UE::Subsonic::FActionHandle& InHandle) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;
#endif // WITH_EDITOR

		// Addressable name of audio component instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		FName Name = "Component01";

		// Scope of component accessor.  If set to event, provided name is used
		// to address the same component within the event, collection the same component
		// within the collection, etc.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Collection;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		ESubsonicAudioComponentAccess Access = ESubsonicAudioComponentAccess::FindOrAdd;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TArray<TInstancedStruct<FSubsonicEventAction_AudioComponentModifierBase>> Modifiers;
	};

	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Play Sound")
	struct FSubsonicEventAction_AudioComponentPlay : public FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_AudioComponentPlay() = default;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;
#endif // WITH_EDITOR

		virtual void Execute(const FSubsonicExecutor& InExecutor, const UE::Subsonic::FActionHandle& InHandle) const override;

	public:
		// Addressable name of audio component instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		FName Name = "Component01";

		// Sound to play.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (IsBindable))
		TObjectPtr<USoundBase> Sound;

		// Scope of component accessor.  If set to event, provided name is used
		// to address the same component within the event, collection the same component
		// within the collection, etc.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Collection;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		ESubsonicAudioComponentAccess Access = ESubsonicAudioComponentAccess::FindOrAdd;
	};

	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Stop Sound")
	struct FSubsonicEventAction_AudioComponentStop : public FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_AudioComponentStop() = default;

		virtual void Execute(const FSubsonicExecutor& InExecutor, const UE::Subsonic::FActionHandle& InHandle) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;
#endif // WITH_EDITOR

		// Addressable name of component/sound instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		FName Name = "Component01";

		// Scope of component to play.  If set to event, provided name is used
		// to address the existing component within the event, collection the existing component
		// within the collection, etc.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Collection;
	};

	USTRUCT(MinimalAPI, BlueprintType, meta = (Abstract, Hidden))
	struct FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifierBase() = default;

		virtual void Execute(UAudioComponent& AudioComponent) const { }
	};

	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Play")
	struct FSubsonicEventAction_AudioComponentModifier_Play : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_Play() = default;

		virtual void Execute(UAudioComponent& AudioComponent) const override;

		// Sound to play.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		float StartTime = 0.0f;
	};

	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Set Attenuation")
	struct FSubsonicEventAction_AudioComponentModifier_SetAttenuation : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_SetAttenuation() = default;

		virtual void Execute(UAudioComponent& AudioComponent) const override;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TObjectPtr<USoundAttenuation> Attenuation;
	};

	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Set Concurrency")
	struct FSubsonicEventAction_AudioComponentModifier_SetConcurrency : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_SetConcurrency() = default;

		virtual void Execute(UAudioComponent& AudioComponent) const override;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TSet<TObjectPtr<USoundConcurrency>> Concurrency;
	};

	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Set Modulation Routing")
	struct FSubsonicEventAction_AudioComponentModifier_SetModulationRouting: public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_SetModulationRouting() = default;

		virtual void Execute(UAudioComponent& AudioComponent) const override;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TSet<TObjectPtr<USoundModulatorBase>> Modulators;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		EModulationDestination Destination = EModulationDestination::Volume;
	
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		EModulationRouting RoutingMethod = EModulationRouting::Inherit;
	};

	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Set Sound")
	struct FSubsonicEventAction_AudioComponentModifier_SetSound : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_SetSound() = default;

		virtual void Execute(UAudioComponent& AudioComponent) const override;

		// Sound to play.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TObjectPtr<USoundBase> Sound;
	};

	USTRUCT(MinimalAPI, BlueprintType, DisplayName = "Stop")
	struct FSubsonicEventAction_AudioComponentModifier_Stop : public FSubsonicEventAction_AudioComponentModifierBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModifier_Stop() = default;

		virtual void Execute(UAudioComponent& AudioComponent) const override;
	};
} // namespace UE::Subsonic