// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "EntityMetaDataNodeColumn.generated.h"

/**
 * The tree node a metadata row (FEntityMetaDataTag) stands for, and the loaded entity row that stands in for it.
 *
 * Private to the module: the node handle is only valid for the tree of the row's world, which only the row's mirror
 * (FEntityMetaDataOutlinerMirror) knows.
 */
USTRUCT(meta = (DisplayName = "Entity Metadata Node"))
struct FEntityMetaDataNodeColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	/** The node of the resolved entity tree of the row's world. */
	UE::EntityMetaData::Read::FResolvedEntityId Node;

	/** The loaded entity row standing in for this row, or InvalidRowHandle. The metadata row is hidden while this is set. */
	UE::Editor::DataStorage::RowHandle LoadedEntityRow = UE::Editor::DataStorage::InvalidRowHandle;

	/** The entity of LoadedEntityRow. Tells an entity that was deleted, which stays in memory marked as garbage, from one that was unloaded. */
	TWeakObjectPtr<const UObject> LoadedEntity;

	/** The package of the node's class while that class is not in memory, or None. */
	FName MissingClassPackage;

	/** Whether the node has no store entity: a child an instance root only gets from its prefab's template. */
	bool bTemplateOnly = false;
};
