// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "DataStorage/MapKey.h"

#include "EditorDataStorageHierarchyColumns.generated.h"

USTRUCT(meta = (DisplayName = "EditorDataHierarchyData (Template)", EditorDataStorage_DynamicColumnTemplate))
struct FEditorDataHierarchyData_Template final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	FTedsRowHandle Parent;

	// A set so children can be removed without searching.
	UPROPERTY()
	TSet<FTedsRowHandle> Children;
};

USTRUCT(meta = (DisplayName = "EditorDataHierarchyParentTag (Template)", EditorDataStorage_DynamicColumnTemplate))
struct FEditorDataHierarchyParentTag_Template : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "EditorDataHierarchyChildTag (Template)", EditorDataStorage_DynamicColumnTemplate))
struct FEditorDataHierarchyChildTag_Template : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Unresolved Parent (Template)", EditorDataStorage_DynamicColumnTemplate))
struct FEditorDataHierarchyUnresolvedParent_Template final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	// The Id used to lookup the parent row every frame
	UE::Editor::DataStorage::FMapKey ParentId;
	
	// The mapping domain the ParentID is looked up in
	FName MappingDomain;
	
};

/**
 * Relations backend only. Holds a parent set through SetParentRow while the child or the parent is reserved but not yet assigned to
 * a table. A relation needs both rows to exist, so the backend keeps the request here and a processor creates the relation once both
 * rows are built. The Legacy backend doesn't need this because it queues its hierarchy columns on reserved rows directly.
 */
USTRUCT(meta = (DisplayName = "Pending Parent (Template)", EditorDataStorage_DynamicColumnTemplate))
struct FEditorDataHierarchyPendingParent_Template final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	FTedsRowHandle Parent;
};

USTRUCT(meta = (DisplayName = "Parent Changed Column (Template)", EditorDataStorage_DynamicColumnTemplate))
struct FEditorDataHierarchyParentChangedTag_Template final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};


namespace UE::Editor::DataStorage
{
	using FHierarchyData_Template = FEditorDataHierarchyData_Template;
	using FHierarchyParentTag_Template = FEditorDataHierarchyParentTag_Template;
	using FHierarchyChildTag_Template = FEditorDataHierarchyChildTag_Template;
	using FHierarchyUnresolvedParentColumn_Template = FEditorDataHierarchyUnresolvedParent_Template;
}
