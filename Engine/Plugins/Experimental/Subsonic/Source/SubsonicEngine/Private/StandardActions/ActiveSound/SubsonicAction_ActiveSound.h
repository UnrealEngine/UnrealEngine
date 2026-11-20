// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "SubsonicActiveSoundModifierBase.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"
#include "SubsonicExecutor.h"
#include "SubsonicGeneratorSourceParameterStore.h"

#include "SubsonicAction_ActiveSound.generated.h"


// Forward Declarations
class UAudioComponent;


namespace UE::Subsonic
{
	USTRUCT(MinimalAPI, DisplayName = "Modify Sound", meta = (Category = "Sound"))
	struct FSubsonicEventAction_ActiveSoundModify : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

	public:
		virtual ~FSubsonicEventAction_ActiveSoundModify() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;
		virtual const FSlateBrush* GetEditorIcon() const override;
#endif // WITH_EDITOR

		// The sound this modifies.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FActiveSoundHandle Handle;

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		ESubsonicActiveSoundAccess Access = ESubsonicActiveSoundAccess::FindOrAdd;

		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TArray<TInstancedStruct<FSubsonicEventAction_ActiveSoundModifierBase>> Modifiers;
	};

	USTRUCT(MinimalAPI, DisplayName = "Play Sound", meta = (Category = "Sound"))
	struct FSubsonicEventAction_ActiveSoundPlay : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_ActiveSoundPlay() = default;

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
		// The sound this plays.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FActiveSoundHandle Handle;

		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		ESubsonicActiveSoundAccess Access = ESubsonicActiveSoundAccess::FindOrAdd;

		// If true, resets parameters not provided. If false, leaves unlisted parameters as set prior to action execution.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		bool bResetParameters = false;

		// Sound to play and the parameter set applied on start.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (HiddenSourceParameters = "ReleaseTime"))
		FGeneratorSourceContext Context;
	};

	USTRUCT(MinimalAPI, DisplayName = "Stop Sound", meta = (Category = "Sound"))
	struct FSubsonicEventAction_ActiveSoundStop : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_ActiveSoundStop() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual const FSlateBrush* GetEditorIcon() const override;
#endif // WITH_EDITOR

		// The sound this stops.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FActiveSoundHandle Handle;
	};
} // namespace UE::Subsonic
