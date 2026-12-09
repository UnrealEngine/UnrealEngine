// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/Function.h"
#include "UMGScannerExtensions.h"

class UClass;

namespace UE::UMGScanner::Private
{
	/** The contributor of the most-derived registered class in Class's ancestry, or null when no class in it has one. */
	const FWidgetContributor* FindWidgetContributor(const UClass& Class);

	/** Calls Visit on each registered extension, in registration order. */
	void ForEachScanExtension(TFunctionRef<void(const FScanExtension& Extension)> Visit);
}
