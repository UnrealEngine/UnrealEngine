// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "UMGScannerConnectionTypes.h"
#include "UObject/NameTypes.h"

class UClass;
class UWidget;

namespace UE::UMGScanner
{
	class FScanContext;

	/** Reads shared across one build, so each listener class's functions are read once. */
	struct FConnectionCache
	{
		TMap<const UClass*, TArray<FName>> Functions;
	};

	/**
	 * The listeners of Widget's dynamic multicast delegate DelegateName, in binding order.
	 * Empty when there is no such delegate or nothing listens.
	 */
	TArray<FUMGScannerHandlerInfo> ReadDelegateListeners(const UWidget& Widget, FName DelegateName, FConnectionCache& Cache);

	/**
	 * What is wired to Widget: its Blueprint-assignable delegates with listeners, then what the scan extensions add. An EventBinding replaces the
	 * Delegate connection of the same name and function. Property bindings into the widget are left out: they carry data to it.
	 */
	TArray<FUMGScannerConnection> ReadWidgetConnections(const UWidget& Widget, FScanContext& Context, FConnectionCache& Cache);
}
