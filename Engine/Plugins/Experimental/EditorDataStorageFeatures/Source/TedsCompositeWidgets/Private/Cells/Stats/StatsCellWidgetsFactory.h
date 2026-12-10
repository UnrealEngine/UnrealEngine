// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "StatsCellWidgetsFactory.generated.h"

/**
 * Registers the widgets that show the columns a statistic is built from, and raises an alert on a statistic for as long as the
 * group it was added to doesn't exist.
 */
UCLASS()
class UStatsCellWidgetsFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UStatsCellWidgetsFactory() override = default;

	void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};
