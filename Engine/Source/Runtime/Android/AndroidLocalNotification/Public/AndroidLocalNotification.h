// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	AndroidLocalNotification.h: Unreal Android local notification interface object.
 =============================================================================*/

#pragma once

#include "LocalNotification.h"

#if PLATFORM_ANDROID
	#include "Android/AndroidApplication.h"
	#include <android_native_app_glue.h>
#endif

#include "Modules/ModuleManager.h"

DECLARE_LOG_CATEGORY_EXTERN(LogAndroidLocalNotification, Log, All);

/**
 * AndroidLocalNotification implementation of an Unreal local notification service.
 */
class FAndroidLocalNotificationService : public ILocalNotificationService
{
public:
	FAndroidLocalNotificationService();

	virtual void ClearAllLocalNotifications() override;
	virtual int32 ScheduleLocalNotificationAtTime(const FDateTime& FireDateTime, bool LocalTime, const FText& Title, const FText& Body, const FText& Action, const FString& ActivationEvent) override;
	virtual int32 ScheduleLocalNotificationAtTimeOverrideId(const FDateTime& FireDateTime, bool LocalTime, const FText& Title, const FText& Body, const FText& Action, const FString& ActivationEvent, int32 IdOverride) override;
	virtual int32 ScheduleLocalNotificationBadgeAtTime(const FDateTime& FireDateTime, bool LocalTime, const FString& ActivationEvent) override;
	virtual void GetLaunchNotification(bool& NotificationLaunchedApp, FString& ActivationEvent, int32& FireDate) override;
	virtual void SetLaunchNotification(FString const& ActivationEvent, int32 FireDate) override;
	virtual void CancelLocalNotification(const FString& ActivationEvent) override;
	virtual void CancelLocalNotification(int NotificationId) override;

private:
	bool	AppLaunchedWithNotification;
	FString	LaunchNotificationActivationEvent;
	int32	LaunchNotificationFireDate;
};
