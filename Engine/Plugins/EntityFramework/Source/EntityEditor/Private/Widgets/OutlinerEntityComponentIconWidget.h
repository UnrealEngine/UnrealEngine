// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/OutlinerIconWidget.h"

#include "OutlinerEntityComponentIconWidget.generated.h"


UCLASS()
class UOutlinerEntityComponentIconWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

USTRUCT()
struct FOutlinerEntityComponentIconWidgetConstructor : public FOutlinerIconWidgetConstructor
{
	GENERATED_BODY()

public:
	FOutlinerEntityComponentIconWidgetConstructor(const UScriptStruct* InTypeInfo = StaticStruct());

protected:
	virtual const FOutlinerIconWidgetLogic& GetLogic() const override;
};
