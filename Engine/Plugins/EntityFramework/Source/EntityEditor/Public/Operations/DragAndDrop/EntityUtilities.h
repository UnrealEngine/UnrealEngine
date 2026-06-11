// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/Handles.h"
#include "Misc/NotNull.h"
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
	
}

#undef UE_API
