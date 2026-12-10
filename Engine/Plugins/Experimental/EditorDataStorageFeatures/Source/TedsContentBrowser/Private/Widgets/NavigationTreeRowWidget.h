// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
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

/** Column added to the widget row of the navigation tree of SNavigableContentView */
USTRUCT(meta = (DisplayName = "Navigation Tree Folder Open"))
struct FNavigationTreeFolderOpenColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	/** Returns true for a row which the tree shows expanded, and for a current folder of the view. In a shared pointer so TEDS can move the column */
	TSharedPtr<const TFunction<bool(UE::Editor::DataStorage::RowHandle)>> IsFolderOpen;
};

/** A folder icon and the label of the row. The icon shows open while FNavigationTreeFolderOpenColumn::IsFolderOpen returns true */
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
