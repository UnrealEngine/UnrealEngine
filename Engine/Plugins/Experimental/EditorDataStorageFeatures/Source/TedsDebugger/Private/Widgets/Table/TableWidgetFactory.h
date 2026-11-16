// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "TableWidgetFactory.generated.h"

/** Registers the widgets that visualize the columns describing a table. */
UCLASS()
class UTableWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UTableWidgetFactory() override = default;

	virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};
