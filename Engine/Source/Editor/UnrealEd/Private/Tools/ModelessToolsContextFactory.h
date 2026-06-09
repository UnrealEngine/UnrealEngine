// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"

#include "ModelessToolsContextFactory.generated.h"

UCLASS()
class UModelessToolsContextDataStorageFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:

	virtual ~UModelessToolsContextDataStorageFactory() override = default;

	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
};
