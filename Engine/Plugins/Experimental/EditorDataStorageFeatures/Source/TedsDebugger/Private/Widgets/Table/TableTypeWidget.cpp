// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Table/TableTypeWidget.h"

#include "Columns/SlateHeaderColumns.h"
#include "Elements/Columns/TableColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TableTypeWidget)

#define LOCTEXT_NAMESPACE "TableTypeWidget"

namespace UE::Editor::DataStorage::Debug
{
	const FSlateBrush* GetTableTypeIcon(EEditorDataStorageTableType Type)
	{
		const FSlateBrush* Icon = nullptr;
		switch (Type)
		{
		case EEditorDataStorageTableType::Declared:
			Icon = FAppStyle::GetBrush("Icons.box-perspective");
			break;
		case EEditorDataStorageTableType::Derivative:
			Icon = FAppStyle::GetBrush("Icons.Duplicate");
			break;
		case EEditorDataStorageTableType::Variant:
			Icon = FAppStyle::GetBrush("Icons.Convert");
			break;
		case EEditorDataStorageTableType::Relation:
			Icon = FAppStyle::GetBrush("Icons.Link");
			break;
		default:
			Icon = FAppStyle::GetBrush("Icons.ErrorWithColor");
			break;
		}
		return Icon;
	}

	FText GetTableTypeText(EEditorDataStorageTableType Type)
	{
		FText Text;
		switch (Type)
		{
		case EEditorDataStorageTableType::Declared:
			Text = LOCTEXT("TableTypeDeclared", "Declared");
			break;
		case EEditorDataStorageTableType::Derivative:
			Text = LOCTEXT("TableTypeDerivative", "Derivative");
			break;
		case EEditorDataStorageTableType::Variant:
			Text = LOCTEXT("TableTypeVariant", "Variant");
			break;
		case EEditorDataStorageTableType::Relation:
			Text = LOCTEXT("TableTypeRelation", "Relation");
			break;
		default:
			Text = LOCTEXT("TableTypeInvalid", "Invalid");
			break;
		}
		return Text;
	}
} // namespace UE::Editor::DataStorage::Debug

FTableTypeWidgetConstructor::FTableTypeWidgetConstructor()
	: Super(FTableTypeWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FTableTypeWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Debug;

	FAttributeBinder Binder(TargetRow, DataStorage);

	return SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SImage)
			.DesiredSizeOverride(FVector2D(TableTypeIconSize, TableTypeIconSize))
			.ColorAndOpacity(FSlateColor::UseForeground())
			.Image(Binder.BindDataCached(&FTableTypeColumn::Type,
				[](const EEditorDataStorageTableType& Type) -> const FSlateBrush*
				{
					return GetTableTypeIcon(Type);
				}))
			.ToolTipText(Binder.BindDataCached(&FTableTypeColumn::Type,
				[](const EEditorDataStorageTableType& Type) -> FText
				{
					return GetTableTypeText(Type);
				}))
		];
}

FTableTypeHeaderWidgetConstructor::FTableTypeHeaderWidgetConstructor()
	: Super(FTableTypeHeaderWidgetConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FTableTypeHeaderWidgetConstructor::CreateWidget(const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage::Debug;

	return SNew(SImage)
		.DesiredSizeOverride(FVector2D(TableTypeIconSize, TableTypeIconSize))
		.ColorAndOpacity(FSlateColor::UseForeground())
		.Image(FAppStyle::GetBrush("Icons.Tag"))
		.ToolTipText(LOCTEXT("TableTypeHeader", "Table type"));
}

bool FTableTypeHeaderWidgetConstructor::FinalizeWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle Row, const TSharedPtr<SWidget>& Widget)
{
	DataStorage->AddColumn(Row, FHeaderWidgetSizeColumn::Fixed(ColumnWidth));
	return true;
}

#undef LOCTEXT_NAMESPACE
