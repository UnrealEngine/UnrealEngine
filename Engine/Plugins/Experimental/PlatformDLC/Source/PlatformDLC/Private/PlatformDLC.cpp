// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlatformDLC.h"
#include "PlatformDLCModule.h"
#include "Containers/Ticker.h"

void FGenericPlatformDLC::PostNotification( FName DLCName, ENotification Notification, bool bSuccess )
{
	UE_LOGF(LogPlatformDLC, Log, "PostNotification %ls: %ls %ls", *DLCName.ToString(), *LexToString(Notification), *LexToString(bSuccess));
	ExecuteOnGameThread( UE_SOURCE_LOCATION, [this, DLCName, Notification, bSuccess]
	{
		NotificationDelegate.Broadcast(DLCName, Notification, bSuccess);
	});
}
