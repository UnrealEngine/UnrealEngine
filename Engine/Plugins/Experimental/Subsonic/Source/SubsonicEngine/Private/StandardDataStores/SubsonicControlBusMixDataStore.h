// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/UnrealString.h"
#include "SoundControlBusMix.h"
#include "StandardDataStores/SubsonicDataStoreBase.h"
#include "SubsonicDataStoreMap.h"
#include "SubsonicExecutor.h"
#include "Templates/UniquePtr.h"
#include "UObject/GCObject.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "SubsonicControlBusMixDataStore.generated.h"

namespace UE::Subsonic
{
	namespace ControlBusMixDataStorePrivate
	{
		// One executor's copy of an instanced mix.
		struct FExecutorMixCopy : public FGCObject
		{
			TObjectPtr<USoundControlBusMix> Copy;

			// The action's mix the copy was made from, compared by identity only.
			TWeakObjectPtr<const USoundControlBusMix> SourceMix;

			double ActivationTimeSeconds = 0.0;

			// False after a Deactivate, while the copy may still be releasing.
			bool bIsActive = false;

			// Whether the copy has a stage with a bus, without which modulation drops it on activation.
			bool HasBusStage() const
			{
				return Copy && Copy->MixStages.ContainsByPredicate([](const FSoundControlBusMixStage& Stage) { return Stage.Bus != nullptr; });
			}

			// Whether the copy is active and, when timed, still within its Duration at NowSeconds.
			bool IsRunning(double NowSeconds) const
			{
				if (!bIsActive || !Copy)
				{
					return false;
				}

				const double Duration = Copy->Duration;
				return Duration < 0.0 || NowSeconds - ActivationTimeSeconds < Duration;
			}

			virtual void AddReferencedObjects(FReferenceCollector& Collector) override
			{
				Collector.AddReferencedObject(Copy);
			}

			virtual FString GetReferencerName() const override
			{
				return TEXT("UE::Subsonic::ExecutorMixCopy");
			}
		};
	} // namespace ControlBusMixDataStorePrivate

	// Holds each executor's copies of instanced Control Bus Mixes, keyed by executor and name, and ends them when the
	// executor unregisters.
	UCLASS(MinimalAPI)
	class USubsonicControlBusMixDataStore final : public USubsonicDataStoreBase
	{
		GENERATED_BODY()

	public:
		virtual void Initialize(FSubsystemCollectionBase& Collection) override;
		virtual void Deinitialize() override;

		virtual const UScriptStruct* GetAudioHandleType() const override;

		virtual void OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor) override;

		// Activates the executor's copy of SourceMix under Name, creating it on first use and refreshing it when
		// SourceMix is a different object than the one it was copied from.
		void ActivateMix(const Core::FExecutorScopeKey& InKey, FName Name, const USoundControlBusMix& SourceMix);

		// Deactivates the executor's copy under Name, keeping it for the next Activate. False when it has no active copy.
		bool DeactivateMix(const Core::FExecutorScopeKey& InKey, FName Name);

		// Whether any executor on this device has an active copy under Name that is still within its Duration.
		bool IsMixActive(FName Name) const;

		// Deactivates every executor's copies on this device, keeping them for the next Activate.
		void DeactivateAllMixes();

	private:
		// Deactivates and drops every copy on this device.
		void RemoveAllMixes();

		using FExecutorMixCopyPtr = TUniquePtr<ControlBusMixDataStorePrivate::FExecutorMixCopy>;

#if WITH_EDITOR
		// Pushes an edit to a source mix into the copies made from it.
		void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent);

		FDelegateHandle OnObjectPropertyChangedHandle;
#endif // WITH_EDITOR

		void DeactivateCopy(USoundControlBusMix& Copy) const;

		Core::TDataStoreMap<FExecutorMixCopyPtr> Mixes;
	};
} // namespace UE::Subsonic
