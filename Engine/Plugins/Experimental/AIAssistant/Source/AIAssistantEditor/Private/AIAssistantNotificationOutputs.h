// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/UniquePtr.h"

#include "AIAssistantNotificationPresenter.h"


namespace UE::AIAssistant
{
	/**
	 * Create the notification outputs for the running editor: the real taskbar, foreground
	 * state and editor sounds. The taskbar badge shows only on platforms that implement
	 * FPlatformMisc::SetBadgeCount.
	 */
	TUniquePtr<INotificationOutputs> MakeEditorNotificationOutputs();
}
