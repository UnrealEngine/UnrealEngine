// Copyright Epic Games, Inc. All Rights Reserved.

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
