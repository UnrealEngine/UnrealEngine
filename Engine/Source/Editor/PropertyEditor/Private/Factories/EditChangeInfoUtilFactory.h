// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"

#include "EditChangeInfoUtilFactory.generated.h"

UCLASS()
class UEditChangeInfoUtilFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual ~UEditChangeInfoUtilFactory() override = default;

	virtual void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
};
