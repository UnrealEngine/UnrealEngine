// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "UObject/ObjectMacros.h"
#include "UserInterfaceActionType.generated.h"

/** Types of user interfaces that can be associated with a user interface action */
UENUM(BlueprintType)
enum class EUserInterfaceActionType : uint8
{
	/** An action which should not be associated with a user interface action */
	None,

	/** Momentary buttons or menu items.  These support enable state, and execute a delegate when clicked. */
	Button,

	/** Toggleable buttons or menu items that store on/off state.  These support enable state, and execute a delegate when toggled. */
	ToggleButton,
		
	/** Radio buttons are similar to toggle buttons in that they are for menu items that store on/off state.  However they should be used to indicate that menu items in a group can only be in one state */
	RadioButton,

	/** Similar to Button but will display a readonly checkbox next to the item. */
	Check,

	/** Similar to Button but has the checkbox area collapsed */
	CollapsedButton
};
