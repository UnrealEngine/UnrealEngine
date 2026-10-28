// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "StatMemoryWidget.generated.h"

class SWidget;

/** Shows the amount of memory a statistic measures. */
USTRUCT()
struct FStatMemoryWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FStatMemoryWidgetConstructor();
	~FStatMemoryWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
