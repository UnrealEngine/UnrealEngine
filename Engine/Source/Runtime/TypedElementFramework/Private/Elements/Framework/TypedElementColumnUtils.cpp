// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/Framework/TypedElementColumnUtils.h"

#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

namespace UE::Editor::DataStorage::ColumnUtils
{
	namespace Private
	{
		static const FName NAME_DynamicTemplateMetadata("EditorDataStorage_DynamicColumnTemplate");
	}
	
	void SetColumnValue(void* ColumnData, const UScriptStruct* ColumnType, FName ArgumentName, const FString& ArgumentValue)
	{
		FProperty* Property = ColumnType->FindPropertyByName(ArgumentName);
		if (!Property)
		{
			Property = ColumnType->CustomFindProperty(ArgumentName);
		}
		if (Property)
		{
			Property->ImportText_Direct(*ArgumentValue, Property->ContainerPtrToValuePtr<uint8>(ColumnData, 0), nullptr, 0);
		}
	}

	void SetColumnValues(void* ColumnData, const UScriptStruct* ColumnType, TConstArrayView<Argument> Arguments)
	{
		for (const Argument& Arg : Arguments)
		{
			SetColumnValue(ColumnData, ColumnType, Arg.Name, Arg.Value);
		}
	}

	bool IsDynamicTemplate(const UScriptStruct* InColumn)
	{
#if WITH_METADATA
		return InColumn != nullptr && InColumn->HasMetaData(Private::NAME_DynamicTemplateMetadata);
#else
		return false;
#endif
	}

	bool IsDerivedFromDynamicTemplate(const UScriptStruct* InColumn)
	{
		return InColumn != nullptr && InColumn->IsA<UTedsDynamicColumn>();
	}

	FName GetDynamicColumnIdentifier(const UScriptStruct* InColumn)
	{
		const UTedsDynamicColumn* DynamicColumn = Cast<const UTedsDynamicColumn>(InColumn);
		return DynamicColumn != nullptr ? DynamicColumn->GetIdentifier() : FName();
	}
} // namespace UE::Editor::DataStorage::ColumnUtils