// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"

#include "EditorDataStorageHierarchyColumns.generated.h"

USTRUCT(meta = (DisplayName = "EditorDataHierarchyData (Template)", EditorDataStorage_DynamicColumnTemplate))
struct FEditorDataHierarchyData_Template final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	FTedsRowHandle Parent;

	UPROPERTY()
	TArray<FTedsRowHandle> Children;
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

namespace UE::Editor::DataStorage
{
	using FHierarchyData_Template = FEditorDataHierarchyData_Template;
	using FHierarchyParentTag_Template = FEditorDataHierarchyParentTag_Template;
	using FHierarchyChildTag_Template = FEditorDataHierarchyChildTag_Template;
}
