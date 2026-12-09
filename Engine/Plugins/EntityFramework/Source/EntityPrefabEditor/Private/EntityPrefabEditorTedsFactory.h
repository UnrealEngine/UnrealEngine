// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "EntityPrefabEditorTedsFactory.generated.h"

UCLASS()
class UEntityPrefabEditorTedsFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual ~UEntityPrefabEditorTedsFactory() override = default;

	virtual void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};