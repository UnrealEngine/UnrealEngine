// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class UIKRetargeterController;

namespace UE::IKRigEditor
{
	// True if InVariableName can be renamed to InNewName, or already has that name once cleaned up.
	// Otherwise false, with the reason in OutReason. Does not log or raise a script error; RenameVariable does that.
	bool CanRenameVariable(const UIKRetargeterController& InController, const FName InVariableName, const FName InNewName, FString& OutReason);
}
