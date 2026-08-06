// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPath.h"

#include "VerseTypeAssetRelationFactory.generated.h"

/**
 * Pending VerseTypeAsset relation: stamped on a Verse type row whose backing asset row is not in TEDS yet.
 * Consumed by the resolve processor, which creates the relation and removes this column once the asset row is available.
 */
USTRUCT(meta = (DisplayName = "Unresolved Verse Type Asset"))
struct FUnresolvedVerseTypeAssetColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	FSoftObjectPath AssetPath;
};

UCLASS()
class UVerseTypeAssetRelationFactory final : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual void RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
};
