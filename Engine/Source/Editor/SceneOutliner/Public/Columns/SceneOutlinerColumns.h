// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "SceneOutlinerPublicTypes.h"
#include "Templates/SharedPointer.h"

#include "SceneOutlinerColumns.generated.h"

class ISceneOutliner;

// Column used to store a reference to the Scene Outliner owning or on a specific row
USTRUCT(meta = (DisplayName = "Outliner"))
struct FSceneOutlinerColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TWeakPtr<ISceneOutliner> Outliner;
};