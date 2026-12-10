// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cells/Stats/StatPercentageWidget.h"

#include "Elements/Columns/StatColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StatPercentageWidget)

namespace UE::Editor::DataStorage::Private
{
	// One decimal so small shares don't round down to nothing.
	static const FNumberFormattingOptions PercentageFormat = FNumberFormattingOptions()
		.SetMinimumFractionalDigits(1)
		.SetMaximumFractionalDigits(1);
} // namespace UE::Editor::DataStorage::Private

FStatPercentageWidgetConstructor::FStatPercentageWidgetConstructor()
	: Super(FStatPercentageWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FStatPercentageWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	FAttributeBinder Binder(TargetRow, DataStorage);

	return SNew(STextBlock)
		.Justification(ETextJustify::Right)
		.Text(Binder.BindData(&FStatPercentageColumn::Percentage,
			[](const float& Percentage)
			{
				// The column holds a figure out of a hundred, while AsPercent scales a fraction back up to one.
				return FText::AsPercent(Percentage / 100.0f, &Private::PercentageFormat);
			}));
}
