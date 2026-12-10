// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"

class SGraphPin;
class UEdGraphPin;

/** Creates the default K2-schema pin widgets. */
struct FK2PinWidgetFactory
{
	/**
	 * Create the default K2 widget for the supplied pin based on its pin type, or null if the pin
	 * type has no dedicated widget. Does not check the pin's schema; most callers want the registered
	 * pin factories (FNodeFactory::CreatePinWidget) instead, which consult this for K2-schema pins.
	 */
	static KISMET_API TSharedPtr<SGraphPin> CreateK2PinWidget(UEdGraphPin* InPin);
};
