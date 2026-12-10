// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"

/////////////////////////////////////////////////////
// FPropertyInterfaceEditorApplicationModes

// This is the list of IDs for Property Interface editor modes
// There is actually only one, as the mode pattern is used to hide what we don't want in the BP editor.
struct FPropertyInterfaceEditorApplicationModes
{
	// Mode constants
	static const FName VariableEditionMode;

	static FText GetLocalizedMode(const FName InMode);

private:
	FPropertyInterfaceEditorApplicationModes() = delete;
};
