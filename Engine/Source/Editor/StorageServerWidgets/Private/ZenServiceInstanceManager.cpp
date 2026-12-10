// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ZenServiceInstanceManager.h"

#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "ZenWidgetTasks.h"

namespace UE::Zen
{

// Avoid process launches on every refresh while no server is running.
static constexpr double FailedResolveRetryIntervalSeconds = 10.0;

// Poll transitional state faster so readiness appears promptly.
static constexpr double StartingResolveRetryIntervalSeconds = 1.5;

// Grace avoids dropping the instance and blanking panels on one transient failure.
static constexpr double UnresponsiveGraceSeconds = 2.0;

// Unreadable/failed status can persist indefinitely; eventually use the slower cadence.
static constexpr int32 MaxStartingResolveRetries = 20;

// Rate-limit run-context file reads independently of widget refreshes.
static constexpr double RunContextCheckIntervalSeconds = 2.0;

TSharedPtr<FZenServiceInstance> FServiceInstanceManager::GetZenServiceInstance() const
{
	check(IsInGameThread());

	if (bInvalidationRequested.exchange(false))
	{
		ApplyInvalidation();
	}

	if (CurrentInstance.IsValid() && (FPlatformTime::Seconds() - LastRunContextCheckSeconds) >= RunContextCheckIntervalSeconds)
	{
		// Health stays valid for the old directory even after run-context actions target a new one.
		LastRunContextCheckSeconds = FPlatformTime::Seconds();
		FZenLocalServiceRunContext RunContext;
		if (TryGetLocalServiceRunContext(RunContext) && !FPaths::IsSamePath(RunContext.GetDataPath(), CurrentDataPath))
		{
			CurrentInstance.Reset();
			LastObservation				= EObservedState::Unknown;
			LastFailedResolveSeconds	= 0.0;
			ConsecutiveNotReadyResolves = 0;
		}
	}

	if (CurrentInstance.IsValid())
	{
		// Existing stats requests feed health; Unknown is not evidence for dropping a new instance.
		if (CurrentInstance->GetServiceHealth() != EZenServiceHealth::Unresponsive)
		{
			UnresponsiveSinceSeconds = 0.0;
			return CurrentInstance;
		}
		// Confirmed wrong identity must not receive the transient-failure grace period.
		if (!CurrentInstance->IsServingAnotherDataDir())
		{
			const double NowSeconds = FPlatformTime::Seconds();
			if (UnresponsiveSinceSeconds == 0.0)
			{
				UnresponsiveSinceSeconds = NowSeconds;
			}
			if (NowSeconds - UnresponsiveSinceSeconds < UnresponsiveGraceSeconds)
			{
				return CurrentInstance;
			}
		}
		UnresponsiveSinceSeconds = 0.0;
		CurrentInstance.Reset();
		// A wedged HTTP endpoint can still resolve through CLI status; back off after dropping it.
		LastObservation			 = EObservedState::Unknown;
		LastFailedResolveSeconds = FPlatformTime::Seconds();
		ResolveRetrySeconds		 = FailedResolveRetryIntervalSeconds;
	}

	if (PendingResolve.IsValid())
	{
		if (!PendingResolve.IsCompleted())
		{
			return nullptr;
		}
		const FResolveResult Resolved = PendingResolve.GetResult();
		PendingResolve = {};
		// A pre-invalidation result must neither restore stale state nor alter the new retry window.
		if (!bPendingResolveStale)
		{
			if (Resolved.State.Port == 0)
			{
				LastObservation			 = Resolved.State.bIsInUse ? EObservedState::NotReady : EObservedState::Stopped;
				LastFailedResolveSeconds = FPlatformTime::Seconds();
				ConsecutiveNotReadyResolves = (LastObservation == EObservedState::NotReady) ? ConsecutiveNotReadyResolves + 1 : 0;
				ResolveRetrySeconds = (LastObservation == EObservedState::NotReady && ConsecutiveNotReadyResolves <= MaxStartingResolveRetries)
					? StartingResolveRetryIntervalSeconds
					: FailedResolveRetryIntervalSeconds;
				return nullptr;
			}
			LastObservation = EObservedState::Running;
			ConsecutiveNotReadyResolves = 0;

			FServiceSettings ServiceSettings;
			ServiceSettings.SettingsVariant.Emplace<FServiceConnectSettings>();
			FServiceConnectSettings& ConnectExistingSettings = ServiceSettings.SettingsVariant.Get<FServiceConnectSettings>();
			ConnectExistingSettings.HostName				 = TEXT("localhost");
			ConnectExistingSettings.Port					 = Resolved.State.Port;
			ConnectExistingSettings.ExpectedDataPath		 = Resolved.DataPath;
			CurrentInstance									 = MakeShared<FZenServiceInstance>(MoveTemp(ServiceSettings));
			CurrentDataPath									 = Resolved.DataPath;
			UnresponsiveSinceSeconds						 = 0.0;
			LastRunContextCheckSeconds						 = FPlatformTime::Seconds();
			return CurrentInstance;
		}
	}

	if (LastFailedResolveSeconds != 0.0 && (FPlatformTime::Seconds() - LastFailedResolveSeconds) < ResolveRetrySeconds)
	{
		return nullptr;
	}

	bPendingResolveStale = false;
	// Captures are independent, but the task's code still belongs to this module.
	PendingResolve = UE::Tasks::Launch(TEXT("ZenServiceInstanceResolve"),
		[]() -> FResolveResult
		{
			FZenLocalServiceRunContext RunContext;
			if (!TryGetLocalServiceRunContext(RunContext))
			{
				// No run context means nothing was ever installed here; the status widget reads the same
				// absence itself and shows "Not installed" regardless of the state reported below.
				return {};
			}
			return {QueryLocalServiceState(*RunContext.GetDataPath()), RunContext.GetDataPath()};
		},
		UE::Tasks::ETaskPriority::BackgroundNormal);
	TrackWidgetTask(PendingResolve);
	return nullptr;
}

FServiceInstanceManager::EObservedState FServiceInstanceManager::GetObservedState() const
{
	check(IsInGameThread());
	return CurrentInstance.IsValid() ? EObservedState::Running : LastObservation;
}

void FServiceInstanceManager::InvalidateZenServiceInstance()
{
	check(IsInGameThread());
	ApplyInvalidation();
}

void FServiceInstanceManager::RequestInvalidation()
{
	bInvalidationRequested.store(true);
}

void FServiceInstanceManager::ApplyInvalidation() const
{
	CurrentInstance.Reset();
	UnresponsiveSinceSeconds = 0.0;
	// Delay the first resolve until the dispatched action can change state; completion invalidates again.
	LastFailedResolveSeconds = FPlatformTime::Seconds();
	ResolveRetrySeconds		 = StartingResolveRetryIntervalSeconds;
	LastObservation			 = EObservedState::Unknown;
	bPendingResolveStale	 = true;
	ConsecutiveNotReadyResolves = 0;
}

}
