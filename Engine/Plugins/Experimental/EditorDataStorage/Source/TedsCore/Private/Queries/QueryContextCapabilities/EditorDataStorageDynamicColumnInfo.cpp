// Copyright Epic Games, Inc. All Rights Reserved.

#include "Queries/QueryContextCapabilities/EditorDataStorageDynamicColumnInfo.h"

namespace UE::Editor::DataStorage::Queries
{
	const UScriptStruct* FDynamicColumnInfoContextCapability::FindDynamicColumnType(
		const UScriptStruct& TemplateType, const FName& Identifier) const
	{
		return GetEnvironment().FindDynamicColumn(TemplateType, Identifier);
	}

	void FDynamicColumnInfoContextCapability::ForEachDynamicColumnType(
		const UScriptStruct& Template, TFunctionRef<void(const UScriptStruct& Type)> Callback) const
	{
		GetEnvironment().ForEachDynamicColumn(Template, Callback);
	}
} // namespace UE::Editor::DataStorage::Queries
