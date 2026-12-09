// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/DeveloperSettings.h"

#include "SceneGraphEditorSettings.generated.h"

/**
 * Settings for the Entity Framework plug-in. Saved per user and shared across projects.
 */
UCLASS(MinimalAPI, config = EditorSettings)
class USceneGraphEditorSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:

	// UDeveloperSettings 
	virtual FName GetContainerName() const override { return FName("Editor"); }
	virtual FName GetCategoryName() const override { return FName("Plugins"); }
	virtual FName GetSectionName() const override { return FName("EntityFramework"); }
	virtual FText GetSectionText() const override;
	virtual FText GetSectionDescription() const override;

	UPROPERTY(config, EditAnywhere, Category = "Edit in Place", Meta = (DisplayName = "Isolated Rendering"))
	bool bIsolateSelectionWhenEditingInPlace = true;

	/** Whether entity labels in the Scene Graph outliners (level editor and prefab editor) display their GUID suffix. */
	UPROPERTY(config, EditAnywhere, Category = "Outliner", Meta = (DisplayName = "Show Entity GUIDs"))
	bool bShowEntityGuidsInOutliner = true;
private:
};