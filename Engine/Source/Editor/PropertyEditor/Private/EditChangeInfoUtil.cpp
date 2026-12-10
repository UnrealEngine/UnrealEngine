// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditChangeInfoUtil.h"

#include "Columns/EditChangeInfoColumns.h"
#include "Factories/EditChangeInfoUtilFactory.h"

#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "UObject/Object.h"

namespace EditChangeInfoUtilLocals
{
	using namespace UE::Editor::DataStorage;

	static TableHandle EditChangeInfoTable = InvalidTableHandle;

	// Used for storing a mapping from a UObject to its current change info row in TEDS.
	const FName EditChangeInfoDomain(TEXT("ObjectToEditChangeInfo"));
}

void UEditChangeInfoUtilFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace EditChangeInfoUtilLocals;
	using namespace UE::Editor::DataStorage;
	Super::RegisterTables(DataStorage);

	EditChangeInfoTable = DataStorage.RegisterTable(
		TTypedElementColumnTypeList<FEditChangeInfoObjectColumn>{},
		TEXT("EditChangeInfoTable"));
}

void UEditChangeInfoUtilFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage::Queries;

	// We use a processor that complains if it ever sees an edit change info row by the time it ticks, because 
	//  change info rows are expected to only be used to carry information across a single Pre/PostEditChange call.
	DataStorage.RegisterQuery(
		Select(
			TEXT("EditChangeInfoUtil: Ensure no leaked change rows"),
			FProcessor(EQueryTickPhase::FrameEnd, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Default))
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FEditChangeInfoObjectColumn& ObjectColumn)
			{
				ensureMsgf(false, TEXT("EditChangeInfoUtil: change row for %s outlived its Pre/PostEditChange call."),
					*GetNameSafe(ObjectColumn.Object.Get()));
				Context.RemoveRow(Row);
			}
		)
		.Compile()
	);
}

namespace UE::Editor::EditChangeInfoUtil
{
UE::Editor::DataStorage::RowHandle CreateChangeRow(const UObject* Object)
{
	using namespace EditChangeInfoUtilLocals;
	using namespace UE::Editor::DataStorage;

	if (!Object)
	{
		return InvalidRowHandle;
	}

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage || EditChangeInfoTable == InvalidTableHandle)
	{
		return InvalidRowHandle;
	}

	const RowHandle ExistingRow = DataStorage->LookupMappedRow(EditChangeInfoDomain, FMapKeyView(Object));
	if (DataStorage->IsRowAvailable(ExistingRow))
	{
		// Hitting this ensure means that we're trying to create a row without releasing the previous one.
		//  It could mean that we're trying to call PreEditChange on the same object again before having called
		//  PostEditChange and following that with a release. In this case, any extra data we might be storing in
		//  the row may not properly reflect what is intended, since the same row is being stomped by another call
		ensureMsgf(false, TEXT("CreateChangeRow called for an object that already has a change row"));
		return ExistingRow;
	}

	const RowHandle Row = DataStorage->AddRow(EditChangeInfoTable);
	if (Row == InvalidRowHandle)
	{
		return InvalidRowHandle;
	}

	if (FEditChangeInfoObjectColumn* Column = DataStorage->GetColumn<FEditChangeInfoObjectColumn>(Row))
	{
		Column->Object = Object;
	}

	DataStorage->MapRow(EditChangeInfoDomain, FMapKey(Object), Row);
	return Row;
}

UE::Editor::DataStorage::RowHandle GetChangeRow(const UObject* Object)
{
	using namespace EditChangeInfoUtilLocals;
	using namespace UE::Editor::DataStorage;

	const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage)
	{
		return InvalidRowHandle;
	}

	const RowHandle Row = DataStorage->LookupMappedRow(EditChangeInfoDomain, FMapKeyView(Object));
	return DataStorage->IsRowAvailable(Row) ? Row : InvalidRowHandle;
}

bool ReleaseChangeRow(UE::Editor::DataStorage::RowHandle Row)
{
	using namespace EditChangeInfoUtilLocals;
	using namespace UE::Editor::DataStorage;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage || !DataStorage->IsRowAvailable(Row))
	{
		return false;
	}

	if (const FEditChangeInfoObjectColumn* Column = DataStorage->GetColumn<FEditChangeInfoObjectColumn>(Row))
	{
		if (const UObject* Object = Column->Object.Get())
		{
			DataStorage->RemoveRowMapping(EditChangeInfoDomain, FMapKeyView(Object));
		}
	}

	DataStorage->RemoveRow(Row);
	return true;
}

FScopedChangeRow::FScopedChangeRow(const UObject* ObjectIn)
{
	using namespace UE::Editor::DataStorage;

	if (!ObjectIn)
	{
		return;
	}

	Row = GetChangeRow(ObjectIn);
	if (!ensureMsgf(Row == InvalidRowHandle, TEXT("Attempting to create a change row for the "
		"same object while the previous is unreleased is currently not supported.")))
	{
		// If we're hitting this ensure, then something will be a bit incorrect regardless of how
		//  we handle things. We'll go the route of keeping Row set for ourselves but not releasing
		//  it in the destructor (because presumably something outside this scope owns it). This way
		//  at least things will work properly if we happen to be adding entirely unrelated columns/data
		//  in the two scopes.
		bOwned = false;
	}
	else
	{
		Row = CreateChangeRow(ObjectIn);
	}
}

FScopedChangeRow::~FScopedChangeRow()
{
	if (bOwned)
	{
		ReleaseChangeRow(Row);
	}
}

bool SetChangeType(UE::Editor::DataStorage::RowHandle Row, EPropertyChangeType::Type ChangeType)
{
	using namespace UE::Editor::DataStorage;

	if (Row == InvalidRowHandle)
	{
		return false;
	}

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage || !DataStorage->IsRowAvailable(Row))
	{
		return false;
	}

	if (FEditChangeInfoChangeTypeColumn* Column = DataStorage->GetColumn<FEditChangeInfoChangeTypeColumn>(Row))
	{
		// Maybe we'll find a reasonable case where we might end up correcting the change type during the call, but seems unlikely
		ensureMsgf(false, TEXT("EditChangeInfoUtil ChangeType was already set for this change. Setting up extra info "
			"for changes is not reentrant on a per-object basis- did we fail to release before setting up next change?"));
		Column->ChangeType = ChangeType;
	}
	else
	{
		DataStorage->AddColumn(Row, FEditChangeInfoChangeTypeColumn{ .ChangeType = ChangeType });
	}
	return true;
}

bool GetChangeType(const UObject* Object, EPropertyChangeType::Type& ChangeTypeOut)
{
	using namespace EditChangeInfoUtilLocals;
	using namespace UE::Editor::DataStorage;

	if (!Object)
	{
		return false;
	}

	const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage)
	{
		return false;
	}

	const RowHandle Row = DataStorage->LookupMappedRow(EditChangeInfoDomain, FMapKeyView(Object));
	if (!DataStorage->IsRowAvailable(Row))
	{
		return false;
	}

	const FEditChangeInfoChangeTypeColumn* Column = DataStorage->GetColumn<FEditChangeInfoChangeTypeColumn>(Row);
	if (!Column)
	{
		return false;
	}

	ChangeTypeOut = Column->ChangeType;
	return true;
}
}//end UE::Editor::EditChangeInfoUtil

