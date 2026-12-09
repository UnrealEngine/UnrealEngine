// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Queries/QueryContextCapabilities/EditorDataStorageDynamicColumnInfo.h"

#include "Queries/QueryContextCapabilities/ContextEnvironment.h"

namespace UE::Editor::DataStorage::Queries
{
	const UScriptStruct* FDynamicColumnInfoContextCapability::GenerateDynamicColumnType(
		IContextEnvironment& Environment, const UScriptStruct& TemplateType, const FName& Identifier)
	{
		return Environment.GetEnvironment()->GetDynamicColumnGenerator().GenerateColumn(TemplateType, Identifier).Type;
	}

	const UScriptStruct* FDynamicColumnInfoContextCapability::FindDynamicColumnType(
		const IContextEnvironment& Environment, const UScriptStruct& TemplateType, const FName& Identifier)
	{
		return Environment.GetEnvironment()->GetDynamicColumnGenerator().FindByTemplateId(TemplateType, Identifier);
	}

	void FDynamicColumnInfoContextCapability::ForEachDynamicColumnType(
		const IContextEnvironment& Environment, const UScriptStruct& TemplateType, TFunctionRef<void(const UScriptStruct& Type)> Callback)
	{
		Environment.GetEnvironment()->GetDynamicColumnGenerator().ForEachDynamicColumn(TemplateType,
			[Callback](const FDynamicColumnGeneratorInfo& Info)
			{
				if (Info.Type)
				{
					Callback(*Info.Type);
				}
			});
	}
} // namespace UE::Editor::DataStorage::Queries
