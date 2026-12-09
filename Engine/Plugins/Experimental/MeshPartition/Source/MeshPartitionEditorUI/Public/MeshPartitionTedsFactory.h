// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"

#include "MeshPartitionTedsFactory.generated.h"

#define UE_API MESHPARTITIONEDITORUI_API

class AActor;
class UWorld;

namespace UE::MeshPartition
{
class UMeshPartitionEditorComponent;
class AMeshPartition;
class UMeshPartitionDefinition;
struct FOnChangedEventInfo;

UCLASS(MinimalAPI)
class UMegaMeshTedsFactory : public UEditorDataStorageFactory
{

public:
	GENERATED_BODY()

public:

	UE_API virtual uint8 GetOrder() const override;

	UE_API virtual void PreRegister(Editor::DataStorage::ICoreProvider& DataStorage) override;
	UE_API virtual void PostRegister(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

	UE_API virtual void RegisterTables(Editor::DataStorage::ICoreProvider& DataStorage,
		Editor::DataStorage::ICompatibilityProvider& CompatibilityDataStorage) override;
	UE_API virtual void RegisterQueries(Editor::DataStorage::ICoreProvider& DataStorage) override;
	UE_API virtual void RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

	UE_API virtual void RegisterWidgetConstructors(Editor::DataStorage::ICoreProvider& DataStorage,
		Editor::DataStorage::IUiProvider& DataStorageUi) const override;
	UE_API virtual void RegisterWidgetPurposes(Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	UE_API virtual void PreShutdown(Editor::DataStorage::ICoreProvider& DataStorage) override;

	/**
	* @return The Mesh Partition picked in the Mesh Partition outliner, if it belongs to InWorld. The pick outlives the
	*         outliner tab, so this is only null when there is none (tab never opened this session, or partition deleted).
	*/
	static UE_API AMeshPartition* GetActiveMeshPartition(const UWorld& InWorld);

public:

	Editor::DataStorage::QueryHandle MegaMeshQuery;
	Editor::DataStorage::QueryHandle DefinitionLayerQueryRO;
	Editor::DataStorage::QueryHandle ActiveLayerQuery;
	Editor::DataStorage::QueryHandle MegaMeshModifierQueryRW;
	Editor::DataStorage::FHierarchyHandle MegaMeshHierarchy;

private:


	std::atomic<bool> bShouldUpdateModifierSortKeys = false;
	std::atomic<bool> bShouldResolveBoundsFiltering = false;
	std::atomic<bool> bShouldInvalidateLayerRows = false;
	std::atomic<bool> bShouldRefreshClusterRows = false;

	void InvalidateLayerRows();
	void ResolveLayerRows();
	void RemoveEmptyLayerRows();
	void GenerateModifierSortKeys();
	void RefreshClusterRows();
	void ResolveBoundsFiltering();
	void CleanMegaMeshRows(uint32 MapFlags);

	void OnMegaMeshChanged(const FOnChangedEventInfo&);
	void OnMeshPartitionDefinitionModified(const FName& InMemberName);
	void OnActorLabelChanged(AActor* InActor);

	Editor::DataStorage::TableHandle MegaMeshTable;
	Editor::DataStorage::TableHandle MegaMeshDefinitionTable;
	Editor::DataStorage::TableHandle MegaMeshDefinitionLayerTable;
	Editor::DataStorage::TableHandle MegaMeshModifierTable;

	Editor::DataStorage::QueryHandle DefinitionLayerQueryRW;
	Editor::DataStorage::QueryHandle DefinitionQuery;
	Editor::DataStorage::QueryHandle MegaMeshQueryRW;
	Editor::DataStorage::QueryHandle ActiveMeshPartitionQuery;
	Editor::DataStorage::QueryHandle UnresolvedRetrievalQuery;
	Editor::DataStorage::QueryHandle BoundsFilterObjectQuery;
};
} // namespace UE::MeshPartition

#undef UE_API
