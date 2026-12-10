// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cells/Stats/StatMemoryWidget.h"

#include "Elements/Columns/StatColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StatMemoryWidget)

FStatMemoryWidgetConstructor::FStatMemoryWidgetConstructor()
	: Super(FStatMemoryWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FStatMemoryWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	FAttributeBinder Binder(TargetRow, DataStorage);

	return SNew(STextBlock)
		.Justification(ETextJustify::Right)
		.Text(Binder.BindData(&FStatMemoryColumn::Bytes,
			[](const uint64& Bytes)
			{
				return FText::AsMemory(Bytes);
			}));
}
