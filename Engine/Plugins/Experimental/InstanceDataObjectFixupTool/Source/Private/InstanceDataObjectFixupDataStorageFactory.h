// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "InstanceDataObjectFixupDataStorageFactory.generated.h"

UCLASS()
class UInstanceDataObjectFixupDataStorageFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UInstanceDataObjectFixupDataStorageFactory() override = default;

	// Hierarchy grouping placeholder rows under their placeholder class-type rows
	static const FName PlaceholderFixupHierarchyName;

	void RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	UE::Editor::DataStorage::QueryHandle GetPlaceholderCountQueryHandle() const { return PlaceholderCountQueryHandle; }

private:
	void SetupQueries_LoosePropertyAlertAction(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;
	void SetupQueries_PlaceholderAlertAction(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;
	void SetupQueries_ConnectPlaceholderFixupHierarchy(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;
	void SetupQueries_PlaceholderCount(UE::Editor::DataStorage::ICoreProvider& DataStorage);
	void SetupQueries_PlaceholderAdditionObserver(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;
	void SetupQueries_PlaceholderRemovalObserver(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;

	static void ShowFixUpToolForPlaceholders(UE::Editor::DataStorage::RowHandle Row);
	static void ShowFixUpToolForLooseProperties(UE::Editor::DataStorage::RowHandle Row);

	UE::Editor::DataStorage::QueryHandle PlaceholderCountQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
};
