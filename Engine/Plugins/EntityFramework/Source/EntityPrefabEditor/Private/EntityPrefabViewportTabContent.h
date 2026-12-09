// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorViewportTabContent.h"
#include "EntityPrefabViewportLayout.h"

/**
* Specific viewport content for the Entity Prefab Editor
*/
class FEntityPrefabViewportTabContent : public FEditorViewportTabContent
{
public:
	/**
	 * Sets the delegate used by every layout this tab creates to have the the editor's context columns put on a viewport's TEDS
	 * UI widget row. The toolkit calls this once, after its widgets are created and before the viewport tab is spawned.
	 */
	void SetConfigureWidgetRowDelegate(FConfigurePrefabViewportWidgetRow InDelegate);

	/**
	 * The prefab editor's viewport comes from a widget purpose and is not necessarily an SEditorViewport, so this asks
	 * the widget rows instead of casting, and returns null when the active purpose produced something else.
	 */
	virtual TSharedPtr<SEditorViewport> GetFirstViewport() override;

protected:
	virtual FName GetLayoutTypeNameFromLayoutString() const override;
	virtual TSharedPtr<FEditorViewportLayout> FactoryViewportLayout(bool bIsSwitchingLayouts) override;

private:
	FConfigurePrefabViewportWidgetRow ConfigureWidgetRowDelegate;
};

