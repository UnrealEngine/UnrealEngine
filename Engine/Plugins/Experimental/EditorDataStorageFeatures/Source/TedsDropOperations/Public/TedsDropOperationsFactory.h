// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/ScopedRowHandle.h"
#include "TedsOperationsFactory.h"

#include "TedsDropOperationsFactory.generated.h"

#define UE_API TEDSDROPOPERATIONS_API

/**
 * Operations system for drop operations.
 * Only operation rows with the "Drop Tag" will be considered by this system.
 */
UCLASS(MinimalAPI)
class UDropOperationsFactory : public UOperationsFactory
{
	GENERATED_BODY()
public:
	UE_API UDropOperationsFactory();
	UE_API virtual ~UDropOperationsFactory() override;
	
	UE_API virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& Storage) override;

	/** Utility method to create a row with columns for the given input arguments. */
	UE_API UE::Editor::DataStorage::RowHandle CreateInputRow(UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle SourceRow, bool bAddDescription = false);

	/** Utility method to create a row with columns for the given input arguments. */
	UE_API UE::Editor::DataStorage::FScopedRow CreateInputRowScoped(UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle SourceRow, bool bAddDescription = false);

	UE::Editor::DataStorage::TableHandle GetInputTable() const              { return InputTable; }
	UE::Editor::DataStorage::TableHandle GetInputTableNoDescription() const { return InputTableNoDescription; }

protected:
	UE_API virtual void GetQueryDescription(UE::Editor::DataStorage::FQueryDescription& OutDescription) const;

protected:
	UE::Editor::DataStorage::TableHandle InputTable;
	UE::Editor::DataStorage::TableHandle InputTableNoDescription;
};

#undef UE_API
