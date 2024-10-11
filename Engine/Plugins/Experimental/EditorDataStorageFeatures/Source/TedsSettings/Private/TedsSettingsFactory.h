// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "TedsSettingsFactory.generated.h"

UCLASS()
class UTedsSettingsFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:

	~UTedsSettingsFactory() override = default;

	void RegisterWidgetConstructors(IEditorDataStorageProvider& DataStorage, IEditorDataStorageUiProvider& DataStorageUi) const override;

};
