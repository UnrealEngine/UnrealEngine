// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneGraphEditorSettings.h"

#define LOCTEXT_NAMESPACE "SceneGraphEditorSettings"

FText USceneGraphEditorSettings::GetSectionText() const
{
	// The plugin in the editor is called Entity Framework, not Scene Graph,
	//  so we'll use that in the user-visible text.
	return LOCTEXT("EntityFrameworkSettingsName", "Entity Framework");
}

FText USceneGraphEditorSettings::GetSectionDescription() const
{
	return LOCTEXT("EntityFrameworkSettingsDescription", "Configure the Entity Framework plugin");
}

#undef LOCTEXT_NAMESPACE