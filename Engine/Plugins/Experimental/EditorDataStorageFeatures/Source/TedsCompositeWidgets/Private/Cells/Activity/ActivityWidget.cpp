// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cells/Activity/ActivityWidget.h"

#include "Elements/Columns/ActivityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ActivityWidget)

#define LOCTEXT_NAMESPACE "ActivityWidget"

UE::Editor::DataStorage::IUiProvider::FPurposeID FActivityWidgetConstructor::GetPurposeID()
{
	return GetPurposeInfo().GeneratePurposeID();
}

UE::Editor::DataStorage::IUiProvider::FPurposeInfo FActivityWidgetConstructor::GetPurposeInfo()
{
	using namespace UE::Editor::DataStorage;

	return IUiProvider::FPurposeInfo("General", "Cell", "Activity", IUiProvider::EPurposeType::UniqueByNameAndColumn,
		LOCTEXT("ActivityPurpose", "Describes a piece of ongoing work from the activity tables, with its progress where known."));
}

FActivityWidgetConstructor::FActivityWidgetConstructor()
	: Super(FActivityWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FActivityWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	FAttributeBinder Binder(TargetRow, DataStorage);
	auto FormatNumber = [](const int32& Value)
		{
			return FText::AsNumber(Value);
		};
	return SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(Binder.BindText(&FTypedElementLabelColumn::Label))
		]
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(STextBlock)
			.Visibility(Binder.BindColumnsPresence<FActivityProgressColumn>([](const bool bHasProgress)
				{
					return bHasProgress ? EVisibility::Visible : EVisibility::Collapsed;
				}))
			.Text(Binder.BindTextFormat(LOCTEXT("Progress", "({Completed} / {Total})"))
				.Arg(TEXT("Completed"), &FActivityProgressColumn::Completed, FormatNumber)
				.Arg(TEXT("Total"), &FActivityProgressColumn::Total, FormatNumber))
		];
}

#undef LOCTEXT_NAMESPACE
