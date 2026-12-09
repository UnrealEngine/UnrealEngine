// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "UMGScannerExtensions.h"
#include "UObject/NameTypes.h"

namespace UE::UMGScanner::CommonUI
{
	/**
	 * UCommonButtonBase keeps these delegates and events protected, so GET_MEMBER_NAME_CHECKED can't name them. The CommonUI spec checks each one
	 * against the class, so a rename fails a test instead of drifting silently.
	 */
	extern const FName OnButtonBaseClickedName;
	extern const FName OnButtonBaseLockClickedName;
	extern const FName BPOnClickedName;
	extern const FName BPOnLockClickedName;

	/** Registers the contributors for CommonUI's widget classes and the extension for its input bindings, adding their handles to OutHandles. */
	void RegisterContributors(TArray<FScannerExtensionHandle>& OutHandles);
}
