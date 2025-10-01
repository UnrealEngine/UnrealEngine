// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/CommonTypes.h"

#include "TedsDropOperationsColumns.generated.h"

USTRUCT(meta = (DisplayName = "Drop Operation"))
struct FDropOperationTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Drop Target"))
struct FDropOperationTargetColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UE::Editor::DataStorage::RowHandle Value;
};

USTRUCT(meta = (DisplayName = "Drop Source"))
struct FDropOperationSourceColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UE::Editor::DataStorage::RowHandle Value;
};

USTRUCT(meta = (DisplayName = "Description"))
struct FDropOperationDescriptionColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	FText Value;
};

USTRUCT(meta = (DisplayName = "Placement Name"))
struct FDropOperationPlacementNameColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	FName Value;
};

USTRUCT(meta = (DisplayName = "Placement Transform"))
struct FDropOperationPlacementTransformColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	FTransform Value;
};

USTRUCT(meta = (DisplayName = "Placement Preview"))
struct FDropOperationPlacementPreviewTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

namespace UE::Editor::DataStorage::DragAndDrop
{
	/** Tag to identify this operation as a drop operation. UDropOperationsFactory will only consider rows with this tag. */
	using FOperationTag = FDropOperationTag;

	using FTargetColumn      = FDropOperationTargetColumn;
	using FSourceColumn      = FDropOperationSourceColumn;
	using FDescriptionColumn = FDropOperationDescriptionColumn;

	using FPlacementNameColumn      = FDropOperationPlacementNameColumn;
	using FPlacementTransformColumn = FDropOperationPlacementTransformColumn;
	using FPlacementPreviewTag      = FDropOperationPlacementPreviewTag;
}
