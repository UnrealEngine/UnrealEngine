// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "UMGScannerExtensions.h"

namespace UE::UMGScanner
{
	/** Registers the contributors for UMG's own widget classes, adding their handles to OutHandles. */
	void RegisterUMGContributors(TArray<FScannerExtensionHandle>& OutHandles);
}
