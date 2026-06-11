// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/OutlinerTextWidget.h"

#include "OutlinerEntityComponentTextWidget.generated.h"


UCLASS()
class UOutlinerEntityComponentTextWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual ~UOutlinerEntityComponentTextWidgetFactory() override = default;

	void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

USTRUCT()
struct FOutlinerEntityComponentTextWidgetConstructor : public FOutlinerTextWidgetConstructor
{
	GENERATED_BODY()

public:

	FOutlinerEntityComponentTextWidgetConstructor();
	virtual ~FOutlinerEntityComponentTextWidgetConstructor() override = default;

private:

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

};
