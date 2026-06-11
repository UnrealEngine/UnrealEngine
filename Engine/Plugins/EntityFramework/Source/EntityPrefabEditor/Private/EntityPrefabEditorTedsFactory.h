// Copyright Epic Games, Inc. All Rights Reserved.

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