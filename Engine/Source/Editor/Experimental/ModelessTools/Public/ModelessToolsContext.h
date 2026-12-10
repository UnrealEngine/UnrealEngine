// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"

#include "ModelessToolsContext.generated.h"

// Tag identifying an object as an UEdModeInteractiveToolsContext.
USTRUCT(meta = (DisplayName = "Object is a Modeless Tools Context"))
struct FModelessToolsContext final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};
