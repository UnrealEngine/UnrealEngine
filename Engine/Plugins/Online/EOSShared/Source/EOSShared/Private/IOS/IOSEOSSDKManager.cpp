// Copyright Epic Games, Inc. All Rights Reserved.
#include "IOSEOSSDKManager.h"

#if WITH_EOS_SDK

#include "IOSAppDelegate.h"
#include "Misc/CoreDelegates.h"

static TAutoConsoleVariable<bool> CVarNotifySDKOnAudioInterruption(
	TEXT("IOSEOSSDK.NotifySDKOnAudioInterruption"),
	true,
	TEXT("Whether to notify EOSSDK on audio interruptions")
);

static void OnUrlOpened(UIApplication* application, NSURL* url, NSString* sourceApplication, id annotation)
{
	// TODO: This is based on a prototype fix on EOS SDK. Once the fix is properly submitted to EOS SDK we should update it
	[[NSNotificationCenter defaultCenter] postNotificationName:@"EOSSDKAuthCallbackNotification" object:nil userInfo: @{@"EOSSDKAuthCallbackURLKey" : url}];
}

FIOSEOSSDKManager::FIOSEOSSDKManager()
: bIsAppOnBackground(false)
, bIsAudioInterrupted(false)

{
	FCoreDelegates::ApplicationHasEnteredForegroundDelegate.AddRaw(this, &FIOSEOSSDKManager::OnApplicationForegroundChanged, false);
	FCoreDelegates::ApplicationWillEnterBackgroundDelegate.AddRaw(this, &FIOSEOSSDKManager::OnApplicationForegroundChanged, true);
	if (CVarNotifySDKOnAudioInterruption.GetValueOnAnyThread())
	{
		FCoreDelegates::AudioInterruptionDelegate.AddRaw(this, &FIOSEOSSDKManager::OnAudioInterruptedNotification);
	}
	FIOSCoreDelegates::OnOpenURL.AddStatic(&OnUrlOpened);
}

FIOSEOSSDKManager::~FIOSEOSSDKManager()
{	
	FCoreDelegates::ApplicationHasEnteredForegroundDelegate.RemoveAll(this);
	FCoreDelegates::ApplicationWillEnterBackgroundDelegate.RemoveAll(this);
	FCoreDelegates::AudioInterruptionDelegate.RemoveAll(this);
}

FString FIOSEOSSDKManager::GetCacheDirBase() const
{
	NSString* BundleIdentifier = [[NSBundle mainBundle]bundleIdentifier];
	NSString* CacheDirectory = NSTemporaryDirectory(); // Potentially use NSCachesDirectory
	CacheDirectory = [CacheDirectory stringByAppendingPathComponent : BundleIdentifier];

	const char* CStrCacheDirectory = [CacheDirectory UTF8String];
	return FString(UTF8_TO_TCHAR(CStrCacheDirectory));
};

void FIOSEOSSDKManager::OnApplicationForegroundChanged(bool bWillBeOnBackground)
{
	bIsAppOnBackground = bWillBeOnBackground;
	UpdateApplicationStatus(bWillBeOnBackground);
}

void FIOSEOSSDKManager::OnAudioInterruptedNotification(bool bInterrupted)
{
	bIsAudioInterrupted = bInterrupted;
	UpdateApplicationStatus(false);
}

void FIOSEOSSDKManager::UpdateApplicationStatus(bool bShouldTick)
{
	EOS_EApplicationStatus NewStatus = EOS_EApplicationStatus::EOS_AS_Foreground; 
	if (bIsAppOnBackground || bIsAudioInterrupted)
	{
		NewStatus = EOS_EApplicationStatus::EOS_AS_BackgroundSuspended;
	}
	OnApplicationStatusChanged(NewStatus);
	if (bShouldTick)
	{
		Tick(0.f);
	}
}

#endif // WITH_EOS_SDK
