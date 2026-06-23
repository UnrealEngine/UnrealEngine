// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"

/**
  * FDeveloperToolSettingsDelegates
  * Delegates that are needed for developer tools to talk to engine/editor
  **/
struct FDeveloperToolSettingsDelegates
{

};

/** Returns true while the editor is deleting/resetting preferences, so settings should skip saving config. */
DECLARE_DELEGATE_RetVal(bool, FOnIsDeletingEditorPreferences);

/** Editor binds this to FUnrealEdMisc::IsDeletePreferences; DeveloperToolSettings consults it instead of depending on UnrealEd. */
DEVELOPERTOOLSETTINGS_API FOnIsDeletingEditorPreferences& OnIsDeletingEditorPreferences();

