// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPrefabEditorSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPrefabEditorSettings)

UEntityPrefabEditorSettings::UEntityPrefabEditorSettings()
	: bShowGridByDefault(true)
	, bEnableLumenGIByDefault(false)
	, bEnableLumenReflectionsByDefault(false)
	, bShowParentRowsWhenFiltered(true)
	, bExpandNewRows(true)
	, bShowComponentsInOutliner(true)
	, bShowRemovedEntitiesInOutliner(true)
	, bShowRemovedComponentsInOutliner(true)
{
}

