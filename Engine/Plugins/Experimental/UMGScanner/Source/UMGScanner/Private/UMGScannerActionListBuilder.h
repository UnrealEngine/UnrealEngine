// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "UMGScannerActionTypes.h"
#include "UMGScannerExtensions.h"

class UWidget;

namespace UE::UMGScanner
{
	/**
	 * What Widget offers, up to nested user widgets unless bIncludeNestedUserWidgets. Game thread only.
	 *
	 * @param MaxDepth Widget levels to read below Widget. 0 reads Widget alone. Negative reads every level.
	 */
	FUMGScannerActionList BuildActionList(const UWidget& Widget, int32 MaxDepth, bool bIncludeNestedUserWidgets);

	/**
	 * Widget's own action named ActionName as BuildActionList lists it, after the folds and merges,
	 * so a press folded into a binding brings the delegate it fires.
	 * The name and the handler fields (FiredDelegate, HandlerObject, HandlerFunction, bHasNativeListeners) are set; the rest is moved out.
	 * Unset when Widget lists no such action.
	 */
	TOptional<FWidgetAction> FindListedAction(const UWidget& Widget, FName ActionName);
}
