// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Engine/DataTable.h"

#include "DataTableToolsetTestFixtures.generated.h"

/** Small row schema used by the DataTableToolset spec's row-editing tests. */
USTRUCT()
struct FDataTableToolsetTestRow : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY()
	float BaseValue = 0.0f;

	UPROPERTY()
	bool bFlag = false;

	UPROPERTY()
	FString Description;

	// UHT only sets CPF_Deprecated for a C++ property name ending in "_DEPRECATED" (a meta=(DeprecatedProperty)
	// key alone is documentation-only and doesn't set the flag) -- and it strips that suffix from
	// GetAuthoredName(), so this reflects as column "bDeprecatedFlag". CPF_Deprecated makes
	// UToolsetLibrary::ListStructProperties (and therefore GetSchema) unconditionally exclude the column, while
	// the DataTable JSON export/import path (which iterates raw struct properties with no such filter) still
	// reads and writes it under that same authored name. This lets the "Deprecated column" spec exercise the
	// real schema/export reconciliation the toolset relies on without needing to mock GetSchema.
	UPROPERTY(meta = (DeprecatedProperty))
	bool bDeprecatedFlag_DEPRECATED = false;
};
