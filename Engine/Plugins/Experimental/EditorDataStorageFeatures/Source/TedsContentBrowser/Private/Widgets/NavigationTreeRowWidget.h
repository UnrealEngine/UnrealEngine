// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "UObject/ObjectMacros.h"

#include "NavigationTreeRowWidget.generated.h"

UCLASS()
class UNavigationTreeRowWidgetFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UNavigationTreeRowWidgetFactory() override = default;

	/** Returns the widget purpose of the rows in the navigation tree of SNavigableContentView */
	static UE::Editor::DataStorage::IUiProvider::FPurposeID GetWidgetPurpose();

	virtual void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;

	virtual void RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

/** A folder icon and the label of the row. The icon shows open while the row is expanded in the tree */
USTRUCT()
struct FNavigationTreeRowWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FNavigationTreeRowWidgetConstructor();

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
