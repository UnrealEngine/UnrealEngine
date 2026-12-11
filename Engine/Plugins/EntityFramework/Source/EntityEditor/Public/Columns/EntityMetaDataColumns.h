// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"

#include "EntityMetaDataColumns.generated.h"

/**
 * Tag on a row that stands for one node of an editor world's resolved entity tree (UEntityWorldMetaData::GetResolvedTree): an entity loading
 * the world would create, whether it is loaded or not. A metadata row has no object: it never carries FEntityTag, a visibility column or a
 * selection column. It carries FTypedElementSyncFromWorldTag in one case only: from the moment it gains its prefab column after it was
 * created, until the end of the next TEDS update. A query on that tag must not assume the row has an object.
 */
USTRUCT(meta = (DisplayName = "Entity Metadata"))
struct FEntityMetaDataTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};
