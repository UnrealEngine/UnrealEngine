// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"

/** 
 * Handle to an active progress notification.
 * Used to update the notification
 */
struct FProgressNotificationHandle
{
	friend class FSlateNotificationManager;

	FProgressNotificationHandle()
		: Id(INDEX_NONE)
	{}

	void Reset() { Id = INDEX_NONE; }
	bool IsValid() const { return Id != INDEX_NONE; }

	bool operator==(const FProgressNotificationHandle& OtherHandle) const
	{
		return Id == OtherHandle.Id;
	}
private:
	FProgressNotificationHandle(int32 InId)
		: Id(InId)
	{}

	int32 Id;
};
