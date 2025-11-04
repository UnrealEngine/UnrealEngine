// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/ScopedRowHandle.h"
#include "TedsOperationSystem.h"

#include "DropOperationSystem.generated.h"

#define UE_API TEDSOPERATIONS_API

USTRUCT(meta = (DisplayName = "Drop Operation"))
struct FDropOperationTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Operations system for drop operations.
 * Only operation rows with the "Drop Tag" will be considered by this system.
 */
UCLASS(MinimalAPI)
class UDropOperationSystem : public UOperationSystem
{
	GENERATED_BODY()
public:
	UE_API UDropOperationSystem();
	UE_API virtual ~UDropOperationSystem() override;
	
	UE_API virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& Storage) override;
	
	/** Utility method to create a batch of rows for the given source rows. */
	UE_API bool CreateInputRows(UE::Editor::DataStorage::FRowHandleArray& OutRows, UE::Editor::DataStorage::FRowHandleArrayView SourceRows,
		UE::Editor::DataStorage::RowHandle TargetRow, bool bAddDescription = false) const;

protected:
	UE_API virtual void GetQueryDescription(UE::Editor::DataStorage::FQueryDescription& OutDescription) const;
};

namespace UE::Editor::DataStorage::Operations
{
	
/** Tag to identify this operation as a drop operation. UDropOperationSystem will only consider rows with this tag. */
using FDropTag = FDropOperationTag;
	
}

#undef UE_API
