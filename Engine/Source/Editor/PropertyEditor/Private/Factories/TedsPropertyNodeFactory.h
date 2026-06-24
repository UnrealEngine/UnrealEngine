// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Columns/TedsPropertyNodeColumns.h"
#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"

#include "TedsPropertyNodeFactory.generated.h"

// Factory that manages registeration of property nodes in TEDS
UCLASS()
class UTedsPropertyEditorFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual ~UTedsPropertyEditorFactory() override = default;

	virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};
