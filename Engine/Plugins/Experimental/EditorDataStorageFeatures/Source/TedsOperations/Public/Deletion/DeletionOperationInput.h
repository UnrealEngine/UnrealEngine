// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"

#include "DeletionOperationInput.generated.h"

USTRUCT(meta = (DisplayName = "Force Deletion"))
struct FDeletionOperationForceTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "Destructor Operation"))
struct FDestructorOperationTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};
namespace UE::Editor::DataStorage::Operations
{
	/** Tag to notify the deletion operation that the input should be force deleted, i.e. regardless of restrictions. */
	using FDeletionForceTag = FDeletionOperationForceTag;
	/** Classifies a deletion operation that destroys existing object(s). */
	using FDestructorTag = FDestructorOperationTag;
}
