// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "StatPercentageWidget.generated.h"

class SWidget;

/** Shows the proportion a statistic measures. */
USTRUCT()
struct FStatPercentageWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FStatPercentageWidgetConstructor();
	~FStatPercentageWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
