// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
