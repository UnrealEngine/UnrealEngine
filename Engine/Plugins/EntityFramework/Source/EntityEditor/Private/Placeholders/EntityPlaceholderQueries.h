// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "EntityPlaceholderQueries.generated.h"

UCLASS()
class UEntityPlaceholderQueries : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UEntityPlaceholderQueries() override = default;

	void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	
private:
	
	void SetupQueries_AddEntityComponentPlaceholderInfo(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;
	void SetupQueries_AddSubobjectPlaceholderInfo(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;
	void SetupQueries_RemovePlaceholderAlert(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;
};
