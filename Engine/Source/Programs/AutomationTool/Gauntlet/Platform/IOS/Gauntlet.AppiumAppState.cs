// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace Gauntlet;

/// <summary>
/// An app's state as reported by Appium's <c>queryAppState</c>.
/// </summary>
/// <see href="https://appium.io/docs/en/latest/reference/api/appium/#response_14"/>
internal enum AppiumAppState
{
	NotInstalled = 0,
	NotRunning = 1,
	RunningInBackgroundOrSuspended = 2,
	RunningInBackground = 3,
	RunningInForeground = 4,
}
