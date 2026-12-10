// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "JsonObjectGraph/NativeLayout.h"
#include "ObjectDataLayout.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/ObjectMacros.h"
#include "DataTableLayouts.generated.h"

// The rows of a data table as its export stores them, read with the code Engine reads them
// with (Engine/Serialization/DataTableSerialization.h).

/** A row of a table: its name, and its value, a value of the struct the table names in RowStruct. */
USTRUCT()
struct FDataTableRowLayout
{
	GENERATED_BODY()

	UPROPERTY()
	FName Name;

	UPROPERTY()
	FInstancedStruct Value;
};

/** UDataTable::Serialize: after the tagged properties, the rows of the table. */
USTRUCT()
struct FDataTableDataLayout : public FObjectDataLayout
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FDataTableRowLayout> Rows;

	DATATABLESTANDALONE_API bool Serialize(FArchive& Ar);
};

template<>
struct TStructOpsTypeTraits<FDataTableDataLayout> : public TStructOpsTypeTraitsBase2<FDataTableDataLayout>
{
	enum
	{
		WithSerializer = true,
	};
};

namespace UE::DataTableStandalone
{
	/** The layouts of this module and the exports each reads. */
	DATATABLESTANDALONE_API TConstArrayView<UE::FNativeLayoutDeclaration> GetExportDataLayouts();
}
