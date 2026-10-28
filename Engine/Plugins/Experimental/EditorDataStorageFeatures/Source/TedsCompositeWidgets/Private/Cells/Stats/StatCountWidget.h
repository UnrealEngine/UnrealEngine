// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "StatCountWidget.generated.h"

class SWidget;

/** Shows the total a statistic counts. */
USTRUCT()
struct FStatCountWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FStatCountWidgetConstructor();
	~FStatCountWidgetConstructor() override = default;

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
