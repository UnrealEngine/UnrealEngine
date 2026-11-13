// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "UMGScannerExtensions.h"

namespace UE::UMGScanner
{
	/** Registers the contributors for UMG's own widget classes, adding their handles to OutHandles. */
	void RegisterUMGContributors(TArray<FScannerExtensionHandle>& OutHandles);
}
