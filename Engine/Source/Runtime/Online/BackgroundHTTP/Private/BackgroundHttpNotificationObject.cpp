// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BackgroundHttpNotificationObject.h"

#include "HAL/CriticalSection.h"
#include "HAL/PlatformMisc.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeLock.h"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#include "LocalNotification.h"

#if PLATFORM_IOS || PLATFORM_TVOS
#import <UIKit/UIKit.h>
#endif

namespace
{
	FCriticalSection PendingMarkerLock;

	FBackgroundHttpNotificationConfig MakeNotificationConfig(FText Title, FText Body, FText Action, const FString& ActivationString, bool bNotifyOnlyOnFullSuccess, bool bOnlySendNotificationInBackground, int32 IdOverride)
	{
		FBackgroundHttpNotificationConfig Config;
		Config.Title = MoveTemp(Title);
		Config.Body = MoveTemp(Body);
		Config.Action = MoveTemp(Action);
		Config.ActivationString = ActivationString;
		Config.bNotifyOnlyOnFullSuccess = bNotifyOnlyOnFullSuccess;
		Config.bOnlySendNotificationInBackground = bOnlySendNotificationInBackground;
		Config.IdOverride = IdOverride;
		return Config;
	}
}

FBackgroundHttpNotificationObject::FBackgroundHttpNotificationObject(FText InNotificationTitle, FText InNotificationBody, FText InNotificationAction, const FString& InNotificationActivationString, bool InNotifyOnlyOnFullSuccess)
	: FBackgroundHttpNotificationObject(InNotificationTitle, InNotificationBody, InNotificationAction, InNotificationActivationString, InNotifyOnlyOnFullSuccess, true, -1)
{
}

FBackgroundHttpNotificationObject::FBackgroundHttpNotificationObject(FText InNotificationTitle, FText InNotificationBody, FText InNotificationAction, const FString& InNotificationActivationString, bool InNotifyOnlyOnFullSuccess, bool InbOnlySendNotificationInBackground, int32 InIdOverride, bool bUnused)
	: FBackgroundHttpNotificationObject(MakeNotificationConfig(MoveTemp(InNotificationTitle), MoveTemp(InNotificationBody), MoveTemp(InNotificationAction), InNotificationActivationString, InNotifyOnlyOnFullSuccess, InbOnlySendNotificationInBackground, InIdOverride))
{
}

FBackgroundHttpNotificationObject::FBackgroundHttpNotificationObject(const FBackgroundHttpNotificationConfig& InConfig)
	: Config(InConfig)
	, bIsInBackground(false)
	, NumFailedDownloads(0)
	, bPostedByPlatform(false)
	, PlatformNotificationService(nullptr)
	, OnApp_EnteringForegroundHandle()
	, OnApp_EnteringBackgroundHandle()
{
	if (GConfig)
	{
		FString ModuleName;
		GConfig->GetString(TEXT("LocalNotification"), TEXT("DefaultPlatformService"), ModuleName, GEngineIni);

		if (ModuleName.Len() > 0)
		{
			// load the module by name from the .ini
			if (ILocalNotificationModule* Module = FModuleManager::LoadModulePtr<ILocalNotificationModule>(*ModuleName))
			{
				PlatformNotificationService = Module->GetLocalNotificationService();
			}
		}
	}

	//Only register with this delegate if we are actually going to monitor background notifications
	if (Config.bOnlySendNotificationInBackground)
	{
		OnApp_EnteringBackgroundHandle = FCoreDelegates::ApplicationWillEnterBackgroundDelegate.AddRaw(this, &FBackgroundHttpNotificationObject::OnApp_EnteringBackground);
		OnApp_EnteringForegroundHandle = FCoreDelegates::ApplicationHasEnteredForegroundDelegate.AddRaw(this, &FBackgroundHttpNotificationObject::OnApp_EnteringForeground);
	}
}

void FBackgroundHttpNotificationObject::OnApp_EnteringForeground()
{
	bIsInBackground = false;
}

void FBackgroundHttpNotificationObject::OnApp_EnteringBackground()
{
	bIsInBackground = true;
}

FBackgroundHttpNotificationObject::~FBackgroundHttpNotificationObject()
{
	if (Config.bOnlySendNotificationInBackground)
	{
		//These should only be registered if bOnlySendNotificationInBackground is set
		FCoreDelegates::ApplicationWillEnterBackgroundDelegate.Remove(OnApp_EnteringBackgroundHandle);
		FCoreDelegates::ApplicationHasEnteredForegroundDelegate.Remove(OnApp_EnteringForegroundHandle);

#if PLATFORM_IOS || PLATFORM_TVOS
		// Temp workaround of ApplicationWillEnterBackgroundDelegate not correctly invoked
		// TODO remove workaround
		bIsInBackground = [UIApplication sharedApplication].applicationState != UIApplicationStateActive;
#endif

		//If we have flagged as only sending notifications when we are in the BG, and we are not in the BG, just early out
		//so we don't send a notification
		if (!bIsInBackground)
		{
			// The downloads are done and nothing will be scheduled, so a later object for the same downloads must stay silent too
			ConsumePendingMarker();
			return;
		}
	}

	if (bPostedByPlatform.load(std::memory_order_relaxed))
	{
		// The platform owns this notification, so a later object for the same downloads must stay silent too
		ConsumePendingMarker();
		return;
	}

	if (nullptr != PlatformNotificationService)
	{
		if (!Config.bNotifyOnlyOnFullSuccess || (NumFailedDownloads == 0))
		{
			if (!ConsumePendingMarker())
			{
				return;
			}

			// Schedule notification slightly in the future to pass checks preventing scheduling the past.
			FDateTime TargetTime = FDateTime::Now() + FTimespan::FromSeconds(1);
			if (nullptr != PlatformNotificationService)
			{
				PlatformNotificationService->ScheduleLocalNotificationAtTimeOverrideId(TargetTime, true, Config.Title, Config.Body, Config.Action, Config.ActivationString, Config.IdOverride);
			}
		}
	}
}

void FBackgroundHttpNotificationObject::NotifyOfDownloadResult(bool bWasSuccess)
{
	if (!bWasSuccess)
	{
		FPlatformAtomics::InterlockedIncrement(&NumFailedDownloads);
	}
}

void FBackgroundHttpNotificationObject::SetPostedByPlatform()
{
	bPostedByPlatform.store(true, std::memory_order_relaxed);
}

bool FBackgroundHttpNotificationObject::ConsumePendingMarker() const
{
	const FBackgroundHttpNotificationPendingMarker& Marker = Config.PendingMarker;
	if (!Marker.IsSet())
	{
		return true;
	}

	UE::TScopeLock Lock(PendingMarkerLock);
	FString Unused;
	if (!FPlatformMisc::GetStoredValue(Marker.StoreId, Marker.Section, Marker.Key, Unused))
	{
		return false;
	}

	FPlatformMisc::DeleteStoredValue(Marker.StoreId, Marker.Section, Marker.Key);
	return true;
}

void FBackgroundHttpNotificationObject::MarkNotificationPending(const FBackgroundHttpNotificationPendingMarker& Marker)
{
	if (!Marker.IsSet())
	{
		return;
	}

	UE::TScopeLock Lock(PendingMarkerLock);
	FPlatformMisc::SetStoredValue(Marker.StoreId, Marker.Section, Marker.Key, TEXT("1"));
}
