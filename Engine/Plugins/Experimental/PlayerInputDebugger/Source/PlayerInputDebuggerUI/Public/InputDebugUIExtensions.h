// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "UObject/SoftObjectPath.h"

class SWidget;

/**
 * Optional host-environment hooks for the debugger UI.
 *
 * The editor module binds asset navigation, editor-only widgets and layout
 * persistence; the standalone PlayerInputDebugger program leaves them unbound and
 * the UI degrades gracefully (plain text instead of hyperlinks, no extra
 * controls, no layout persistence).
 */
struct FInputDebugUIExtensions
{
	/**
	 * Opens an asset in the host's asset editor. Paths may reference a
	 * Blueprint-generated class (e.g. "/Game/UI/WBP_Foo.WBP_Foo_C"); the
	 * handler is expected to resolve those back to the generating asset.
	 */
	TDelegate<void(const FSoftObjectPath&)> OnNavigateToAsset;

	/** Creates host-specific extra controls for the Input Devices tab (e.g. PIE device-mapping-policy simulation). */
	TDelegate<TSharedRef<SWidget>()> MakeDevicesTabExtensionWidget;

	/** Ini file used to persist the panel's sub-tab layout; empty disables persistence. */
	FString LayoutIniFileName;

	bool CanNavigateToAssets() const
	{
		return OnNavigateToAsset.IsBound();
	}
};
