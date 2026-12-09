// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RegisterDeletionOperations.h"

#include "Deletion/DeletionOperationInput.h"
#include "Deletion/DeletionOperationSystem.h"
#include "Editor/UnrealEdEngine.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "TedsActorTableNames.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Selection.h"
#include "UnrealEdGlobals.h"

#define LOCTEXT_NAMESPACE "ActorDeletionOperation"

namespace UE::Editor::DataStorage::Operations
{
namespace ActorDeletionOperation_Private
{
	static bool Probe(const ICoreProvider& Storage, RowHandle InputRow)
	{
		using namespace UE::Editor::DataStorage::ActorCompatibility;
		RowHandle RowToDelete = Utilities::GetSourceRow(Storage, InputRow);
		return Storage.IsInTable(RowToDelete, StandardActorTableName);
	}

	static TOptional<FResult> DeleteActor(ICoreProvider& Storage, RowHandle InputRow, bool bApply)
	{
		using namespace UE::Editor::DataStorage::ActorCompatibility;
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
		
		if (!Storage.IsInTable(RowToDelete, StandardActorTableName))
		{
			if (OutDescription)
			{
				*OutDescription = LOCTEXT("UnsupportedSourceRow", "Source is not an actor.");
			}
			return {};
		}

		const FTypedElementUObjectColumn* ObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(RowToDelete);
		AActor* Actor = ObjectColumn ? CastChecked<AActor>(ObjectColumn->Object, ECastCheckedType::NullAllowed) : nullptr;
		if (!Actor)
		{
			if (OutDescription)
			{
				*OutDescription = LOCTEXT("InvalidActor", "Actor is invalid.");
			}
			return {};
		}

		if (!bApply)
		{
			if (OutDescription)
			{
				*OutDescription = LOCTEXT("DeleteActor", "Delete Actor.");
			}
			return FResult();
		}

		UWorld* World = Actor->GetWorld();
		USelection* Selection = GUnrealEd->GetSelectedActors();
		UTypedElementSelectionSet* SelectionSet = Selection ? Selection->GetElementSelectionSet() : nullptr;
		bool bVerifyDeletionCanHappen = !Storage.HasColumns<FDeletionForceTag>(InputRow);
		constexpr bool bWarnAboutReferences = false;
		constexpr bool bWarnAboutSoftReferences = false;
		GUnrealEd->DeleteActors({ Actor }, World, SelectionSet, bVerifyDeletionCanHappen, bWarnAboutReferences, bWarnAboutSoftReferences);
		
		FRowHandleArray Removed;
		Removed.Add(InputRow);
		return FResult{ .Removed = MoveTemp(Removed) };
	}

	static bool Test(ICoreProvider& Storage, RowHandle InputRow)
	{
		return DeleteActor(Storage, InputRow, false).IsSet();
	}

	static TOptional<FResult> Apply(ICoreProvider& Storage, RowHandle InputRow)
	{
		return DeleteActor(Storage, InputRow, true);
	}
}

void RegisterDeleteActor(ICoreProvider& Storage)
{
	if (UDeletionOperationSystem* System = Storage.FindFactory<UDeletionOperationSystem>())
	{
		const RowHandle OperationRow = System->AddOperation(
			"DeleteActor",
			ActorDeletionOperation_Private::Apply,
			ActorDeletionOperation_Private::Test,
			ActorDeletionOperation_Private::Probe
		);
		if (Storage.IsRowAvailable(OperationRow))
		{
			Storage.AddColumn<FDestructorTag>(OperationRow);
		}
	}
}
	
}

#undef LOCTEXT_NAMESPACE
