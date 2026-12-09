// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "InstanceDataObjectFixupDataStorageFactory.generated.h"

// Dirties an actor row whose placeholder alert needs re-evaluating because a descendant placeholder changed.
USTRUCT(meta = (DisplayName = "Actor Has Placeholder Status Dirty"))
struct FActorHasPlaceholderStatusDirtyTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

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

	void RegisterLoosePropertyToolQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage);
	void UnregisterLoosePropertyToolQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage);

	void RegisterPlaceholderToolQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage);
	void UnregisterPlaceholderToolQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage);

	UE::Editor::DataStorage::QueryHandle GetPlaceholderCountQueryHandle() const { return PlaceholderCountQueryHandle; }
	UE::Editor::DataStorage::QueryHandle GetPlaceholderTypeRowsQueryHandle() const { return PlaceholderTypeRowsQueryHandle; }

private:
	void RegisterQueries_LoosePropertyAlertAction(UE::Editor::DataStorage::ICoreProvider& DataStorage);
	void RegisterQueries_PlaceholderAlertAction(UE::Editor::DataStorage::ICoreProvider& DataStorage);
	void RegisterQueries_ConnectPlaceholderFixupHierarchy(UE::Editor::DataStorage::ICoreProvider& DataStorage);
	void RegisterQueries_PlaceholderCount(UE::Editor::DataStorage::ICoreProvider& DataStorage);
	void RegisterQueries_PlaceholderTypeRows(UE::Editor::DataStorage::ICoreProvider& DataStorage);
	void RegisterQueries_PlaceholderAdditionObserver(UE::Editor::DataStorage::ICoreProvider& DataStorage);
	void RegisterQueries_PlaceholderRemovalObserver(UE::Editor::DataStorage::ICoreProvider& DataStorage);
	void RegisterQueries_ActorPlaceholderAlert(UE::Editor::DataStorage::ICoreProvider& DataStorage);

	static void ShowFixUpToolForPlaceholders(UE::Editor::DataStorage::RowHandle Row);
	static void ShowFixUpToolForLooseProperties(UE::Editor::DataStorage::RowHandle Row);

	UE::Editor::DataStorage::QueryHandle LoosePropertyAlertActionQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle PlaceholderAlertActionQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle EntityHasPlaceholderAlertActionQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle ConnectPlaceholderHierarchyQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle ReconnectPlaceholderHierarchyQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle DisconnectPlaceholderHierarchyQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle PlaceholderCountQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle PlaceholderTypeRowsQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle PlaceholderAdditionObserverQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle PlaceholderRemovalObserverQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle ActorHasPlaceholderAlertActionQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle MarkActorPlaceholderStatusDirtyOnAddQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle MarkActorPlaceholderStatusDirtyOnRemoveQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle PlaceholderObjectQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle ActorHasPlaceholderAlertQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;
};
