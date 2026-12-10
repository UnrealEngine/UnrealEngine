// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioDefines.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "StandardDataStores/SubsonicStandardDataStoreHandles.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"
#include "UObject/ObjectPtr.h"

#include "SubsonicAction_ControlBusMix.generated.h"

class USoundControlBusMix;
struct FSlateBrush;

namespace AudioModulation
{
	class FAudioModulationManager;
}

#define UE_API SUBSONICENGINE_API

namespace UE::Subsonic
{
	class USubsonicEventCollection;

	// Where a Mix action's mix comes from.
	USTRUCT(MinimalAPI)
	struct FControlBusMixSource
	{
		GENERATED_BODY()

		virtual ~FControlBusMixSource() = default;
	};

	// A mix asset, shared with everything else that activates it.
	USTRUCT(MinimalAPI, DisplayName = "Asset")
	struct FControlBusMixSource_Asset : public FControlBusMixSource
	{
		GENERATED_BODY()

		// The Control Bus Mix asset to activate or deactivate.
		UPROPERTY(EditAnywhere, Category = "Mix", meta = (NoBinding))
		TObjectPtr<USoundControlBusMix> Mix;
	};

	// A mix authored on the action and addressed by the action's Name. Each executor activates its own copy; it isn't linked to any asset.
	USTRUCT(MinimalAPI, DisplayName = "Instance")
	struct FControlBusMixSource_Instanced : public FControlBusMixSource
	{
		GENERATED_BODY()

		// Activate Mix only, outered to the collection and edited on the card. Deactivate Mix leaves it null.
		UPROPERTY(Instanced, meta = (NoBinding))
		TObjectPtr<USoundControlBusMix> Mix;
	};

	// What Activate Mix and Deactivate Mix share: where the mix comes from and, for an instanced mix, its name.
	USTRUCT(MinimalAPI, meta = (Abstract, Hidden))
	struct FSubsonicEventAction_ControlBusMixBase : public Core::FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_ControlBusMixBase() = default;

		// The asset, or Activate Mix's instanced mix. Null when none is set.
		UE_INTERNAL UE_API USoundControlBusMix* GetMix() const;

		UE_INTERNAL UE_API bool IsInstanced() const;

		// The instanced mix's name: the name Name binds to (see Core::FSubsonicEventActionBase::GetAudioHandleName).
		UE_INTERNAL UE_API FName GetMixHandleName() const;

#if WITH_EDITOR
		// Binds Name to InName, or unbinds it for NAME_None.
		UE_INTERNAL UE_API void SetMixHandleName(FName InName);

		// Shows Name only for an instanced mix.
		virtual bool IsPropertyVisible(FName PropertyName) const override;

		// Leaves Name unset: the user names an instanced mix when switching to it.
		virtual void InitializeDefaultName(const UScriptStruct* ActionStruct, FName BaseName) override;
#endif // WITH_EDITOR

		// Where the mix comes from: an Asset shared by everything that activates it, or an Instance on this action,
		// which each executor runs its own copy of.
		UPROPERTY(EditAnywhere, NoClear, Category = "Mix", meta = (NoBinding, ExcludeBaseStruct))
		TInstancedStruct<FControlBusMixSource> MixSource = TInstancedStruct<FControlBusMixSource>::Make<FControlBusMixSource_Asset>();

		// The instanced mix's handle. Only one Activate Mix per handle in a collection;
		// an instanced Deactivate Mix of this handle stops it.
		UPROPERTY(EditAnywhere, Category = "Mix", meta = (NoBinding))
		FControlBusMixHandle Handle;
	};

	// Activates a Control Bus Mix for as long as its Duration.
	USTRUCT(MinimalAPI, DisplayName = "Activate Mix", meta = (Category = "Modulation"))
	struct FSubsonicEventAction_ControlBusMixActivate : public FSubsonicEventAction_ControlBusMixBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_ControlBusMixActivate() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;

		virtual const FSlateBrush* GetEditorIcon() const override;

		virtual void IsDataValid(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;

		// Gives an instanced source without a mix a new one in InOuter, the collection, making its name unique.
		virtual bool OnPostEditChange(const Core::FActionHandle& InHandle, bool bInIsInteractive, UObject* InOuter) override;

		// Gives a copied instanced source a copy of its mix in InOuter, the collection, and a unique name that the instanced
		// Deactivate Mix actions copied with it follow.
		virtual void OnPostDuplicate(TConstArrayView<Core::FSubsonicEventActionDefinition*> InCopiedActions, UObject* InOuter) override;

		// Gives an instanced source without a mix a new one in InCollection, with InCopyFrom's settings when set. The action
		// switched from a mix asset has no name, as a sync drops the name of a hidden handle member, and is left for the user
		// to name.
		UE_INTERNAL UE_API void EnsureInstancedMix(USubsonicEventCollection& InCollection, const USoundControlBusMix* InCopyFrom);
#endif // WITH_EDITOR
	};

	// Stops a Control Bus Mix: an asset or this executor's instanced mix.
	USTRUCT(MinimalAPI, DisplayName = "Deactivate Mix", meta = (Category = "Modulation"))
	struct FSubsonicEventAction_ControlBusMixDeactivate : public FSubsonicEventAction_ControlBusMixBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventAction_ControlBusMixDeactivate() = default;

		virtual void Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const override;

#if WITH_EDITOR
		virtual FText GetDisplayInfo() const override;

		virtual const FSlateBrush* GetEditorIcon() const override;

		virtual void IsDataValid(const Core::FSubsonicEventCollectionDefinition& Definition, const Core::FSubsonicEvent& OwningEvent, int32 ActionIndex, TArray<Core::Validation::FSubsonicDataValidationContext>& OutValidationContext) const override;
#endif // WITH_EDITOR
	};

	namespace ControlBusMixAction
	{
		// Null when the device is gone or has no modulation plugin enabled. INDEX_NONE is the main device.
		UE_INTERNAL UE_API AudioModulation::FAudioModulationManager* FindModulationManager(::Audio::FDeviceId DeviceId);

		// Copies Duration, Retrigger and stages, with no transaction. Not Bypass, which the card can't show or clear.
		UE_INTERNAL UE_API void CopyMixSettings(const USoundControlBusMix& Source, USoundControlBusMix& Target);

#if WITH_EDITOR
		// Producer of the instanced mix name findings: a name two Activate Mix actions use, or one no Activate Mix has.
		UE_INTERNAL extern UE_API const FName InstancedMixNamesProducerId;

		// The base name a copied instanced Activate Mix that has no name gets.
		UE_INTERNAL extern UE_API const FName DefaultInstancedMixName;

		// The names of the instanced Activate Mix actions in the effective collection other than Excluded, sorted.
		UE_INTERNAL UE_API TArray<FName> GetInstancedMixNames(const Core::FSubsonicEventCollectionDefinition& Definition, const FSubsonicEventAction_ControlBusMixActivate* Excluded = nullptr);

		// BaseName, or BaseName with the first number suffix that isn't in TakenNames.
		UE_INTERNAL UE_API FName MakeUniqueInstancedMixName(FName BaseName, TConstArrayView<FName> TakenNames);

		// The mix's Duration in seconds, or "until deactivated" when negative.
		UE_INTERNAL UE_API FText GetLifetimeText(const USoundControlBusMix& InMix);

		// Whether an executor on the device has the instanced mix Name active. A timed mix counts until its Duration ends.
		UE_INTERNAL UE_API bool IsInstancedMixActive(::Audio::FDeviceId DeviceId, FName Name);

		// Marks every executor's instanced mix on the device inactive and deactivates it, as when the device's mixes are reset.
		UE_INTERNAL UE_API void DeactivateInstancedMixes(::Audio::FDeviceId DeviceId);
#endif // WITH_EDITOR
	} // namespace ControlBusMixAction
} // namespace UE::Subsonic

#undef UE_API // SUBSONICENGINE_API
