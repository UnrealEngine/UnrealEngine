// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/OutlinerIconWidget.h"

#include "OutlinerEntityIconWidget.generated.h"


UCLASS()
class UOutlinerEntityIconWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

USTRUCT()
struct FOutlinerEntityIconWidgetConstructor : public FOutlinerIconWidgetConstructor
{
	GENERATED_BODY()

public:
	FOutlinerEntityIconWidgetConstructor(const UScriptStruct* InTypeInfo = StaticStruct());

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

protected:
	virtual const FOutlinerIconWidgetLogic& GetLogic() const override;
};
