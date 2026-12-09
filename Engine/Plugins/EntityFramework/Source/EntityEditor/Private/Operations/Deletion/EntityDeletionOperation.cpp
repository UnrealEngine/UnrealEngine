// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RegisterDeletionOperations.h"

#include "Columns/EntityIdentificationColumns.h"
#include "Deletion/DeletionOperationInput.h"
#include "Deletion/DeletionOperationSystem.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Entity.h"
#include "LevelEntity.h"

#define LOCTEXT_NAMESPACE "EntityDeletionOperation"

namespace UE::Editor::DataStorage::Operations
{
namespace EntityDeletionOperation_Private
{
	static bool Probe(const ICoreProvider& Storage, RowHandle InputRow)
	{
		RowHandle RowToDelete = Utilities::GetSourceRow(Storage, InputRow);
		return Storage.HasColumns<FEntityTag>(RowToDelete);
	}

	static TOptional<FResult> DeleteEntity(ICoreProvider& Storage, RowHandle InputRow, bool bApply)
	{
		FText* OutDescription = Utilities::GetDescriptionPtr(Storage, InputRow);
		
		RowHandle RowToDelete = Utilities::GetSourceRow(Storage, InputRow);
		if (RowToDelete == InvalidRowHandle)
		{
			if (OutDescription)
			{
				*OutDescription = LOCTEXT("InvalidSourceRow", "Source row is invalid.");
			}
			return {};
		}
		
		if (!Storage.HasColumns<FEntityTag>(RowToDelete))
		{
			if (OutDescription)
			{
				*OutDescription = LOCTEXT("UnsupportedSourceRow", "Source is no entity.");
			}
			return {};
		}

		const FTypedElementUObjectColumn* ObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(RowToDelete);
		verse::entity* Entity = ObjectColumn ? CastChecked<verse::entity>(ObjectColumn->Object, ECastCheckedType::NullAllowed) : nullptr;
		if (!Entity)
		{
			if (OutDescription)
			{
				*OutDescription = LOCTEXT("InvalidEntity", "Entity is invalid.");
			}
			return {};
		}

		ALevelEntity* LevelEntity = ALevelEntity::GetLevelEntityActor(Entity);
		if (!LevelEntity)
		{
			if (OutDescription)
			{
				*OutDescription = LOCTEXT("NoLevelEntity", "Level entity actor not found.");
			}
			return {};
		}

		if (!bApply)
		{
			if (OutDescription)
			{
				*OutDescription = LOCTEXT("DeleteEntity", "Delete Entity.");
			}
			return FResult();
		}

		AEntityProxyActor* Proxy = LevelEntity->GetEntityProxyFromEntity(Entity);
		LevelEntity->DestroyEntity(Entity, Proxy);

		FRowHandleArray Removed;
		Removed.Add(InputRow);
		return FResult{ .Removed = MoveTemp(Removed) };
	}

	static bool Test(ICoreProvider& Storage, RowHandle InputRow)
	{
		return DeleteEntity(Storage, InputRow, false).IsSet();
	}

	static TOptional<FResult> Apply(ICoreProvider& Storage, RowHandle InputRow)
	{
		return DeleteEntity(Storage, InputRow, true);
	}
}

void RegisterDeleteEntity(ICoreProvider& Storage)
{
	if (UDeletionOperationSystem* System = Storage.FindFactory<UDeletionOperationSystem>())
	{
		const RowHandle OperationRow = System->AddOperation(
			"DeleteEntity",
			EntityDeletionOperation_Private::Apply,
			EntityDeletionOperation_Private::Test,
			EntityDeletionOperation_Private::Probe
		);
		if (Storage.IsRowAvailable(OperationRow))
		{
			Storage.AddColumn<FDestructorTag>(OperationRow);
		}
	}
}
	
}

#undef LOCTEXT_NAMESPACE