// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "ClothEditorOptions.generated.h"

/** A settings class used to store and retreive user settings related to the Cloth Editor */
UCLASS(hidecategories = Object, config = EditorPerProjectUserSettings, MinimalAPI)
class UChaosClothEditorOptions : public UObject
{
	GENERATED_UCLASS_BODY()

public:

	/** Whether Chaos Cloth Assets open in the Dataflow Editor (vs in the Cloth Editor) */
	UPROPERTY(config)
	bool bClothAssetsOpenInDataflowEditor;
};
