// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/OutlinerEntityMetaDataTextWidget.h"

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutlinerEntityMetaDataTextWidget)

FOutlinerEntityMetaDataTextWidgetConstructor::FOutlinerEntityMetaDataTextWidgetConstructor()
	: Super(FOutlinerEntityMetaDataTextWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FOutlinerEntityMetaDataTextWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow, const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	if (!DataStorage || !DataStorage->IsRowAvailable(TargetRow))
	{
		return SNew(STextBlock);
	}

	return CreateNonEditableWidget(DataStorage, DataStorageUi, TargetRow, WidgetRow, Arguments);
}
