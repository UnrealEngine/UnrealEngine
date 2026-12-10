// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Widgets/OutlinerEntityTextWidget.h"

#include "OutlinerEntityMetaDataTextWidget.generated.h"

//! Label of an entity metadata row (FEntityMetaDataTag): the entity's name and its unique id suffix, shown as a loaded entity's label is,
//! but never editable, as there is no object to rename.
USTRUCT()
struct FOutlinerEntityMetaDataTextWidgetConstructor : public FOutlinerEntityTextWidgetConstructor
{
	GENERATED_BODY()

public:
	FOutlinerEntityMetaDataTextWidgetConstructor();
	virtual ~FOutlinerEntityMetaDataTextWidgetConstructor() override = default;

	//! Always routes to the non-editable widget.
	virtual TSharedPtr<SWidget> CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow, const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};
