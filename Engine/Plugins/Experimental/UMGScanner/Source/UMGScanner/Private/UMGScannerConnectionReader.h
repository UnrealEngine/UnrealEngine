// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "UMGScannerConnectionTypes.h"
#include "UObject/NameTypes.h"
#include "UObject/ScriptDelegates.h"

class UObject;
class UWidget;

namespace UE::UMGScanner
{
	class FScanContext;

	/**
	 * The listeners of Widget's dynamic multicast delegate DelegateName, in binding order.
	 * Empty when there is no such delegate or nothing listens.
	 */
	TArray<FUMGScannerHandlerInfo> ReadDelegateListeners(const UWidget& Widget, FName DelegateName);

	/**
	 * A live object and a function it runs. FunctionName is None for a native delegate whose function can't be read;
	 * Object is null for one with no object.
	 */
	struct FBoundFunction
	{
		const UObject* Object = nullptr;
		FName FunctionName;
	};

	/** The listeners of a dynamic multicast delegate in the order a broadcast runs them, read through its public API only. */
	TArray<FBoundFunction> ReadDelegateListeners(const FMulticastScriptDelegate& Delegate);

	/**
	 * Everything that runs, in order, when ActionName runs on Widget, the action's owner, as GetActions lists the action: the handler
	 * its contributor or a scan extension names (an input binding's, a Blueprint override the action calls), then every listener of
	 * the delegate the action fires, including a delegate a folded press brought. Empty when nothing readable runs; unset when Widget
	 * lists no such action.
	 */
	TOptional<TArray<FBoundFunction>> ReadActionFunctions(const UWidget& Widget, FName ActionName);

	/**
	 * What is wired to Widget: its Blueprint-assignable delegates with listeners, then what the scan extensions add. An EventBinding replaces the
	 * Delegate connection of the same name and function. Property bindings into the widget are left out: they carry data to it.
	 */
	TArray<FUMGScannerConnection> ReadWidgetConnections(const UWidget& Widget, FScanContext& Context);
}
