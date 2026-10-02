// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "VerseTypeAssetRelationFactory.generated.h"

UCLASS()
class UVerseTypeAssetRelationFactory final : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual void RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
};
