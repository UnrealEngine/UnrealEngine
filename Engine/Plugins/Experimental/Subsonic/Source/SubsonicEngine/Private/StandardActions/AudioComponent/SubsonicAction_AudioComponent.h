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
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FName Name;

		// Scope of component accessor.  If set to executor, named AudioComponent is
		// accessible only by pool of sibling event actions for a given
		// executor instance. If set to global, accesses any named AudioComponent
		// in the global pool.
		// Not editable ahead of its deprecation; an action keeps the scope it was authored with.
		UPROPERTY(meta = (NoBinding))
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Executor;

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
		virtual FText GetDisplayInfo() const override;
		virtual const FSlateBrush* GetEditorIcon() const override;
		virtual void IsDataValid(const Core::FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;
		virtual void OnPostLoad() override;
#endif // WITH_EDITOR

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

	public:
		// Addressable name of audio component instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FName Name;

		// Scope of component accessor.  If set to executor, named AudioComponent is
		// accessible only by pool of sibling event actions for a given
		// executor instance. If set to global, accesses any named AudioComponent
		// in the global pool.
		// Not editable ahead of its deprecation; an action keeps the scope it was authored with.
		UPROPERTY(meta = (NoBinding))
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Executor;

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
		virtual FText GetDisplayInfo() const override;
		virtual const FSlateBrush* GetEditorIcon() const override;
#endif // WITH_EDITOR

		// Addressable name of component/sound instance.
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (NoBinding))
		FName Name;

		// Scope of component accessor.  If set to executor, named AudioComponent is
		// accessible only by pool of sibling event actions for a given
		// executor instance. If set to global, accesses any named AudioComponent
		// in the global pool.
		// Not editable ahead of its deprecation; an action keeps the scope it was authored with.
		UPROPERTY(meta = (NoBinding))
		ESubsonicExecutionScope Scope = ESubsonicExecutionScope::Executor;
	};
} // namespace UE::Subsonic
