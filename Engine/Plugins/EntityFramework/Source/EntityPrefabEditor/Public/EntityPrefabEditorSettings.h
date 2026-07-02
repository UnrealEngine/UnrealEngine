// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorViewportCameraSpeedSettings.h"
#include "EntityPrefabEditorSettings.generated.h"

/**
 * Settings for the EntityPrefab asset editor
 */
UCLASS(config=EditorPerProjectUserSettings)
class UEntityPrefabEditorSettings : public UObject
{
	GENERATED_BODY()

public:
	UEntityPrefabEditorSettings();

	/** Indicates whether or not the grid must be shown by default when the editor is opened */
	UPROPERTY(config, EditAnywhere, Category="Grid")
	bool bShowGridByDefault;

	UPROPERTY(config, EditAnywhere, Category = GlobalIllumination, meta = (ToolTip = "Allows Lumen Global Illumination in entity prefab editor viewports. This improves visuals and helps with setting up lighting in prefabs at the cost of memory and performance."))
	bool bAllowLumenGI;

	UPROPERTY(config, EditAnywhere, Category = Reflections, meta = (ToolTip = "Allows Lumen Reflections in entity prefab editor viewports. This improves visuals and helps with setting up lighting in prefabs at the cost of memory and performance."))
	bool bAllowLumenReflections;

	UPROPERTY(config, EditAnywhere, Category = "Outliner")
	bool bShowParentRowsWhenFiltered;

	UPROPERTY(config, EditAnywhere, Category = "Outliner")
	bool bExpandNewRows;

	UPROPERTY(config, EditAnywhere, Category = "Outliner", meta = (ToolTip = "Show components in the outliner."))
	bool bShowComponentsInOutliner;

	UPROPERTY(config, EditAnywhere, Category = "Outliner", meta = (ToolTip = "Show entities in the outliner that have been removed from prefab instances."))
	bool bShowRemovedEntitiesInOutliner;

	UPROPERTY(config, EditAnywhere, Category = "Outliner", meta = (ToolTip = "Show components in the outliner that have been removed from prefab instances."))
	bool bShowRemovedComponentsInOutliner;

	/** The camera speed settings for the prefab editor viewport. */
	UPROPERTY(config, EditAnywhere, Category=Controls)
	FEditorViewportCameraSpeedSettings CameraSpeedSettings;
};
