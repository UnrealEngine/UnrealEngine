// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorViewportTabContent.h"

/**
* Specific viewport content for the Entity Prefab Editor
*/
class FEntityPrefabViewportTabContent : public FEditorViewportTabContent
{
protected:
	virtual FName GetLayoutTypeNameFromLayoutString() const override;
	virtual TSharedPtr<FEditorViewportLayout> FactoryViewportLayout(bool bIsSwitchingLayouts) override;
};

