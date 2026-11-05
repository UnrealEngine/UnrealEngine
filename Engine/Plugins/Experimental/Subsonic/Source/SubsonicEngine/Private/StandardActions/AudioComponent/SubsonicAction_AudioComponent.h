// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "SubsonicAudioComponentModifierBase.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"
#include "SubsonicExecutor.h"
#include "SubsonicGeneratorSourceParameterStore.h"

#include "SubsonicAction_AudioComponent.generated.h"


// Forward Declarations
class UAudioComponent;


namespace UE::Subsonic
{
	USTRUCT(MinimalAPI, DisplayName = "Modify AudioComponent", meta = (Category = "Audio Component (Legacy)"))
	struct FSubsonicEventAction_AudioComponentModify : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_AudioComponentModify() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;
		virtual const FSlateBrush* GetEditorIcon() const override;
#endif // WITH_EDITOR

		// Addressable name of audio component instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding, SubsonicNameType = "AudioComponent"))
		FName Name;

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		ESubsonicAudioComponentAccess Access = ESubsonicAudioComponentAccess::FindOrAdd;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TArray<TInstancedStruct<FSubsonicEventAction_AudioComponentModifierBase>> Modifiers;
	};

	USTRUCT(MinimalAPI, DisplayName = "Play AudioComponent", meta = (Category = "Audio Component (Legacy)"))
	struct FSubsonicEventAction_AudioComponentPlay : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_AudioComponentPlay() = default;

#if WITH_EDITOR
		virtual const FSlateBrush* GetEditorIcon() const override;
		virtual FText GetHeaderFormat() const override;
		virtual void IsDataValid(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;
		virtual void OnPostLoad() override;

		// Drops the parameters the Sound does not expose, which a Sound set outside the Inspector, such as from the row
		// header, leaves behind.
		virtual bool OnPostEditChange(const Core::FActionHandle& InHandle, bool bInIsInteractive, UObject* InOuter) override;
#endif // WITH_EDITOR

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

	public:
		// Addressable name of audio component instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding, SubsonicNameType = "AudioComponent"))
		FName Name;

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		ESubsonicAudioComponentAccess Access = ESubsonicAudioComponentAccess::FindOrAdd;

		// If true, resets parameters not provided. If false, leaves unlisted parameters as set prior to action execution.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		bool bResetParameters = false;

		// Sound to play and the parameter set applied on start.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (HiddenSourceParameters = "ReleaseTime"))
		FGeneratorSourceContext Context;
	};

	USTRUCT(MinimalAPI, DisplayName = "Stop AudioComponent", meta = (Category = "Audio Component (Legacy)"))
	struct FSubsonicEventAction_AudioComponentStop : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_AudioComponentStop() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual const FSlateBrush* GetEditorIcon() const override;
#endif // WITH_EDITOR

		// Addressable name of component/sound instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding, SubsonicNameType = "AudioComponent"))
		FName Name;
	};
} // namespace UE::Subsonic
