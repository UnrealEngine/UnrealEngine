// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Math/Transform.h"
#include "Misc/NotNull.h"
#include "Misc/Optional.h"
#include "SceneGraphUtil.h"

namespace verse
{
class entity;
}
namespace UE::Editor::DataStorage
{
class ICoreProvider;
}
namespace UE::SceneGraphUtil
{
struct FCreateEntityParams;
}
namespace UE::Editor::DataStorage::Operations
{
struct FResult;
}

#define UE_API ENTITYEDITOR_API

namespace UE::Editor::DataStorage::Operations::Utilities
{

struct FCreateEntityParams : public SceneGraphUtil::FCreateEntityParams
{
	using SceneGraphUtil::FCreateEntityParams::FCreateEntityParams;

	/**
	 * World-space drop location and surface alignment. CreateEntity composes the entity's authored local transform onto it,
	 * so the authored rotation, scale and offset are kept relative to the drop.
	 */
	TOptional<FTransform> DropTransform;
	bool bPreview = false;
};
	
struct FCreateEntityResult
{
	TNotNull<verse::entity*> Entity;
	RowHandle                Row;
};

/** Does a general test if the input is valid for entities. */
UE_API bool IsValidEntityInput(const ICoreProvider& Storage, RowHandle InputRow, FText* OutDescription);
	
/** Returns the entity assigned to the given row. */
UE_API verse::entity* GetEntityFromRow(const ICoreProvider& Storage, RowHandle Row);

/** Returns the entity assigned to the target column's row of the given input row. */
UE_API verse::entity* GetTargetEntity(const ICoreProvider& Storage, RowHandle InputRow, FText* OutError);

/** Returns the entity assigned to the target column's row of the given input row. */
UE_API verse::entity* GetTargetEntityWithAssetValidation(const ICoreProvider& Storage, RowHandle InputRow, const FAssetData& AssetData, FText* OutError);

/** Returns a display format name of the given entity (no id suffix). */
UE_API FText GetPlainEntityName(TNotNull<const verse::entity*> Entity);

/** Parses the given input row for columns that can be assigned to the given params (name, transform etc.).*/
UE_API void ParseCreateEntityParams(FCreateEntityParams& InOutParams, const ICoreProvider& Storage, RowHandle InputRow);

/** Creates an entity for the given params and returns it along with its row handle. */
UE_API FCreateEntityResult CreateEntity(ICoreProvider& Storage, const FCreateEntityParams& Params);

/**
 * Moves an existing preview entity by composing the world-space drop transform onto its authored local transform.
 * The authored transform is treated as relative to the drop rather than the parent, so the preview matches 
 * the final drop regardless of which parent each is created under.
 */
void PlaceEntityAtDropTransform(TNotNull<verse::entity*> Entity, const FTransform& AuthoredLocalTransform, const FTransform& DropTransform, bool bInteractive);
	
}

#undef UE_API
