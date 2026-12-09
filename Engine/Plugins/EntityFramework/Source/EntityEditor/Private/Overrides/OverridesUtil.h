// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

struct FPropertyRowExtensionButton;
class FPropertyPath;

namespace UE::SceneGraphEditorUIUtil
{
	/**
	 * Creates a button for displaying override status of a property and modifying it.
	 */
	bool InitializeDetailPanelOverrideButton(UObject* Object, TSharedRef<FPropertyPath> TrimmedPropertyPath,
		TFunction<void()> ResetToDefaultFunc, FPropertyRowExtensionButton& ButtonToInitialize);
}