// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"

#include "ModelessToolsContext.generated.h"

// Tag identifying an object as an UEdModeInteractiveToolsContext.
USTRUCT(meta = (DisplayName = "Object is a Modeless Tools Context"))
struct FModelessToolsContext final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};
