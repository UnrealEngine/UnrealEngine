// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "HAL/Platform.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

// Persisted value, read and written through FPlatformMisc stored values, shared by every notification object created for
// the same downloads so they post at most once, see FBackgroundHttpNotificationConfig::PendingMarker
struct FBackgroundHttpNotificationPendingMarker
{
	FString StoreId;
	FString Section;
	FString Key;

	bool IsSet() const
	{
		return !Key.IsEmpty();
	}
};

struct FBackgroundHttpNotificationConfig
{
	FText Title;
	FText Body;
	FText Action;
	FString ActivationString;

	bool bNotifyOnlyOnFullSuccess = false;
	bool bOnlySendNotificationInBackground = true;

	int32 IdOverride = -1;

	FBackgroundHttpNotificationPendingMarker PendingMarker;
};

class FBackgroundHttpNotificationObject
	: public TSharedFromThis<FBackgroundHttpNotificationObject, ESPMode::ThreadSafe>
{
public:
	BACKGROUNDHTTP_API explicit FBackgroundHttpNotificationObject(const FBackgroundHttpNotificationConfig& InConfig);
	BACKGROUNDHTTP_API FBackgroundHttpNotificationObject(FText InNotificationTitle, FText InNotificationBody, FText InNotificationAction, const FString& InNotificationActivationString, bool InNotifyOnlyOnFullSuccess);
	BACKGROUNDHTTP_API FBackgroundHttpNotificationObject(FText InNotificationTitle, FText InNotificationBody, FText InNotificationAction, const FString& InNotificationActivationString, bool InNotifyOnlyOnFullSuccess, bool bOnlySendNotificationInBackground, int32 InIdOverride, bool bUnused = false);
	BACKGROUNDHTTP_API ~FBackgroundHttpNotificationObject();

	BACKGROUNDHTTP_API void NotifyOfDownloadResult(bool bWasSuccess);

	static BACKGROUNDHTTP_API void MarkNotificationPending(const FBackgroundHttpNotificationPendingMarker& Marker);

private:
	void OnApp_EnteringBackground();
	void OnApp_EnteringForeground();

	bool ConsumePendingMarker() const;

private:
	FBackgroundHttpNotificationConfig Config;

	volatile bool bIsInBackground;
	volatile int32 NumFailedDownloads;

	class ILocalNotificationService* PlatformNotificationService;

	FDelegateHandle OnApp_EnteringForegroundHandle;
	FDelegateHandle OnApp_EnteringBackgroundHandle;

	//No default constructor
	FBackgroundHttpNotificationObject() {}
};

typedef TSharedPtr<FBackgroundHttpNotificationObject, ESPMode::ThreadSafe> FBackgroundHttpNotificationObjectPtr;
