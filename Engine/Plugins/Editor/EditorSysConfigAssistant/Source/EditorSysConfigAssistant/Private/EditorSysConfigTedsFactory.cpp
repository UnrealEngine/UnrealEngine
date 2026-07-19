// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorSysConfigTedsFactory.h"

#include "EditorSysConfigColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

void UEditorSysConfigTedsFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	DataStorage.RegisterTable<FEditorSysConfigFeatureDataColumn>(UE::EditorSysConfigAssistant::FeatureDataTableName);
}
