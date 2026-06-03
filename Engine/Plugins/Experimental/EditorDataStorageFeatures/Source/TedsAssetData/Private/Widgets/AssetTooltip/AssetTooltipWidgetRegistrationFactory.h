// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"

#include "AssetTooltipWidgetRegistrationFactory.generated.h"

// Registers the General.Cell parent purpose plus the Tooltip sub-purpose.
UCLASS()
class UAssetTooltipWidgetRegistrationFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UAssetTooltipWidgetRegistrationFactory() override = default;

	TEDSASSETDATA_API virtual void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};
