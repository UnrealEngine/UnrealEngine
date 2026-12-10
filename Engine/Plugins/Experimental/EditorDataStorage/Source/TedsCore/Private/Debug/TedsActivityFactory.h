// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "TedsActivityFactory.generated.h"

/**
 * Sets up the tables that ongoing work is published into, so tools can show what's still in progress without knowing about the
 * systems doing the work. Only a few rows are expected at any time, so the tables use a small chunk size.
 */
UCLASS()
class UTedsActivityFactory final : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UTedsActivityFactory() override = default;

	void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
};
