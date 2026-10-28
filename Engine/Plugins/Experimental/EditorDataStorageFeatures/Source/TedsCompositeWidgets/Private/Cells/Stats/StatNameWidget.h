// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "StatNameWidget.generated.h"

class SWidget;

/** Shows what a statistic is called, explaining what it measures in the tooltip. */
USTRUCT()
struct FStatNameWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FStatNameWidgetConstructor();
	~FStatNameWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
