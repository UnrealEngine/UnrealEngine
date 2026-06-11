// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"

#include "SceneGraphEditorSettings.generated.h"

/**
 * Settings for the Entity Framework plug-in.
 */
UCLASS(MinimalAPI, config = EditorPerProjectUserSettings)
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
private:
};