// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardEventSubscribers/SubsonicControlBusMixSubscriber.h"

#include "AudioModulation.h"
#include "HAL/PlatformTime.h"
#include "SoundControlBusMix.h"
#include "StandardActions/SubsonicAction_ControlBusMix.h"
#include "SubsonicCoreLog.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubsonicControlBusMixSubscriber)


namespace UE::Subsonic
{
	void USubsonicControlBusMixSubscriber::Initialize(FSubsystemCollectionBase& Collection)
	{
		Super::Initialize(Collection);

#if WITH_EDITOR
		OnObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(this, &USubsonicControlBusMixSubscriber::OnObjectPropertyChanged);
#endif // WITH_EDITOR
	}

	void USubsonicControlBusMixSubscriber::Deinitialize()
	{
#if WITH_EDITOR
		FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(OnObjectPropertyChangedHandle);
#endif // WITH_EDITOR

		RemoveAllMixes();
		Super::Deinitialize();
	}

	void USubsonicControlBusMixSubscriber::OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor)
	{
		const Core::FExecutorScopeKey Key(InExecutor);
		MixStore.ForEach(Key, [this](FName, FExecutorMixCopyPtr& Entry)
		{
			if (Entry.IsValid() && Entry->Copy)
			{
				DeactivateCopy(*Entry->Copy);
			}
		});
		MixStore.Remove(Key);
	}

	void USubsonicControlBusMixSubscriber::ActivateMix(const Core::FExecutorScopeKey& InKey, FName Name, const USoundControlBusMix& SourceMix)
	{
		using namespace ControlBusMixSubscriberPrivate;

		AudioModulation::FAudioModulationManager* Manager = ControlBusMixAction::FindModulationManager(GetAudioDeviceId());
		if (!Manager)
		{
			// Set only when the line prints, so turning on Verbose later still shows it.
			static bool bLoggedNoModulation = false;
			if (!bLoggedNoModulation && UE_LOG_ACTIVE(LogSubsonic, Verbose))
			{
				bLoggedNoModulation = true;
				UE_LOGF(LogSubsonic, Verbose, "Activate Mix skipped instanced mix '%ls': audio device %u is gone or has no modulation plugin enabled. Logged once.", *Name.ToString(), GetAudioDeviceId());
			}
			return;
		}

		// Reference into the store, so nothing below may add to or remove from it.
		FExecutorMixCopyPtr& Entry = MixStore.FindOrAdd(InKey, Name);
		if (!Entry.IsValid())
		{
			Entry = MakeUnique<FExecutorMixCopy>();
		}

		if (!Entry->Copy)
		{
			const FName BaseName = MakeObjectNameFromDisplayLabel(Name.ToString(), NAME_None);
			const FName CopyName = MakeUniqueObjectName(this, USoundControlBusMix::StaticClass(), BaseName);
			Entry->Copy = NewObject<USoundControlBusMix>(this, CopyName, RF_Transient);
			UE_LOGF(LogSubsonic, VeryVerbose, "Activate Mix: created copy '%ls' of instanced mix '%ls' for %ls.", *CopyName.ToString(), *Name.ToString(), *InKey.ToString());
		}

		const USoundControlBusMix* CopiedFrom = Entry->SourceMix.Get();
		if (CopiedFrom != &SourceMix)
		{
			ControlBusMixAction::CopyMixSettings(SourceMix, *Entry->Copy);
			Entry->SourceMix = &SourceMix;
			UE_LOGF(LogSubsonic, VeryVerbose, "Activate Mix: copied instanced mix '%ls' settings into '%ls'.", *Name.ToString(), *Entry->Copy->GetName());
		}

		Entry->ActivationTimeSeconds = FPlatformTime::Seconds();
		Entry->bIsActive = true;

		UE_LOGF(LogSubsonic, VeryVerbose, "Activate Mix: instanced mix '%ls' for %ls.", *Name.ToString(), *InKey.ToString());
		Manager->ActivateBusMix(*Entry->Copy);
	}

	bool USubsonicControlBusMixSubscriber::DeactivateMix(const Core::FExecutorScopeKey& InKey, FName Name)
	{
		FExecutorMixCopyPtr* EntryPtr = MixStore.Find(InKey, Name);
		if (!EntryPtr || !EntryPtr->IsValid())
		{
			return false;
		}

		ControlBusMixSubscriberPrivate::FExecutorMixCopy& Entry = **EntryPtr;
		if (!Entry.bIsActive)
		{
			return false;
		}

		// Kept, so an Activate during the release re-enables this copy rather than stacking a second one.
		Entry.bIsActive = false;
		if (Entry.Copy)
		{
			DeactivateCopy(*Entry.Copy);
		}
		return true;
	}

	void USubsonicControlBusMixSubscriber::DeactivateAllMixes()
	{
		MixStore.ForEach([this](const Core::FExecutorScopeKey&, const FName&, FExecutorMixCopyPtr& Entry)
		{
			if (!Entry.IsValid() || !Entry->bIsActive)
			{
				return;
			}

			Entry->bIsActive = false;
			if (Entry->Copy)
			{
				DeactivateCopy(*Entry->Copy);
			}
		});
	}

	void USubsonicControlBusMixSubscriber::RemoveAllMixes()
	{
		MixStore.Empty([this](FName, FExecutorMixCopyPtr& Entry)
		{
			if (Entry.IsValid() && Entry->Copy)
			{
				DeactivateCopy(*Entry->Copy);
			}
		});
	}

	bool USubsonicControlBusMixSubscriber::IsMixActive(FName Name) const
	{
		const double NowSeconds = FPlatformTime::Seconds();
		bool bIsActive = false;
		MixStore.ForEach([Name, NowSeconds, &bIsActive](const Core::FExecutorScopeKey&, const FName& CopyName, const FExecutorMixCopyPtr& Entry)
		{
			if (CopyName == Name && Entry.IsValid() && Entry->IsRunning(NowSeconds))
			{
				bIsActive = true;
			}
		});
		return bIsActive;
	}

#if WITH_EDITOR
	void USubsonicControlBusMixSubscriber::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent)
	{
		using namespace ControlBusMixSubscriberPrivate;

		const USoundControlBusMix* EditedMix = Cast<USoundControlBusMix>(Object);
		if (!EditedMix)
		{
			return;
		}

		AudioModulation::FAudioModulationManager* Manager = ControlBusMixAction::FindModulationManager(GetAudioDeviceId());
		const double NowSeconds = FPlatformTime::Seconds();
		MixStore.ForEach([EditedMix, Manager, NowSeconds](const Core::FExecutorScopeKey&, const FName&, FExecutorMixCopyPtr& Entry)
		{
			if (!Entry.IsValid() || !Entry->Copy)
			{
				return;
			}

			const USoundControlBusMix* CopiedFrom = Entry->SourceMix.Get();
			if (CopiedFrom != EditedMix)
			{
				return;
			}

			// A copy whose Duration ran out has stopped in modulation; a longer Duration mustn't mark it running again.
			const bool bWasRunning = Entry->IsRunning(NowSeconds);
			if (!bWasRunning)
			{
				Entry->bIsActive = false;
			}

			// Modulation drops a mix with no bus stages as soon as it activates, so there's no proxy to update.
			const bool bHadProxy = Entry->HasBusStage();
			ControlBusMixAction::CopyMixSettings(*EditedMix, *Entry->Copy);
			if (!Manager || !bWasRunning)
			{
				return;
			}

			// Both restart the Duration.
			if (bHadProxy)
			{
				Manager->UpdateMix(*Entry->Copy);
			}
			else
			{
				Manager->ActivateBusMix(*Entry->Copy);
			}
			Entry->ActivationTimeSeconds = NowSeconds;
		});
	}
#endif // WITH_EDITOR

	void USubsonicControlBusMixSubscriber::DeactivateCopy(USoundControlBusMix& Copy) const
	{
		AudioModulation::FAudioModulationManager* Manager = ControlBusMixAction::FindModulationManager(GetAudioDeviceId());
		if (!Manager)
		{
			return;
		}

		UE_LOGF(LogSubsonic, VeryVerbose, "Deactivate Mix: instanced mix copy '%ls' on audio device %u.", *Copy.GetName(), GetAudioDeviceId());
		Manager->DeactivateBusMix(Copy);
	}
} // namespace UE::Subsonic
