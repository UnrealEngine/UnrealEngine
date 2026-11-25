// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "ActivityCellWidgetsFactory.generated.h"

/** Registers the purpose and widgets that show the ongoing work published into the activity tables. */
UCLASS()
class UActivityCellWidgetsFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UActivityCellWidgetsFactory() override = default;

	virtual void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
	virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};
