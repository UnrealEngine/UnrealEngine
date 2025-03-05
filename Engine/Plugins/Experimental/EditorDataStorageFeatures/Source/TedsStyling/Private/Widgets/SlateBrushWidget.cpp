// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SlateBrushWidget.h"

#include "Columns/TedsStylingColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Styling/SlateStyleRegistry.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

void USlateStylePreviewWidget::RegisterWidgetConstructors(IEditorDataStorageProvider& DataStorage,
	IEditorDataStorageUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	DataStorageUi.RegisterWidgetFactory<FSlateStylePreviewWidgetConstructor>(TEXT("General.RowLabel"),
		TColumn<FNameColumn>() && TColumn<FSlateStyleTag>("Icon") && TColumn<FSlateStyleSetTag>());
	
	DataStorageUi.RegisterWidgetFactory<FSlateStylePreviewWidgetConstructor>(TEXT("General.Cell"),
		TColumn<FNameColumn>() && TColumn<FSlateStyleTag>("Icon")  && TColumn<FSlateStyleSetTag>());

	DataStorageUi.RegisterWidgetFactory<FSlateIconWidgetConstructor>(TEXT("SlateGallery.Icons"));
}

FSlateIconWidgetConstructor::FSlateIconWidgetConstructor()
	: Super(StaticStruct())
{
	
}

TSharedPtr<SWidget> FSlateIconWidgetConstructor::CreateWidget(IEditorDataStorageProvider* DataStorage, IEditorDataStorageUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	UE::Editor::DataStorage::FAttributeBinder Binder(TargetRow, DataStorage);

	const FVector2D& SlateIconSize = Binder.BindData(&FIconSizeColumn::IconSize, [](const FVector2D& IconSize)
		{
			// If the size of the icon is (0,0)/empty, set it to the default of 16x16
			return IconSize.IsZero() ? FVector2D(16.0f, 16.0f) : IconSize;
		}).Get();
	
	TSharedPtr<SWidget> IconWidget = SNew(SBox)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SImage)
				.ToolTipText(Binder.BindText(&FNameColumn::Name))
				.DesiredSizeOverride(SlateIconSize)
				.Image_Lambda([DataStorage, TargetRow]()
					{
						const FNameColumn* StyleNameColumn = DataStorage->GetColumn<FNameColumn>(TargetRow);

						const FSlateStyleSetColumn* StyleSetColumn = DataStorage->GetColumn<FSlateStyleSetColumn>(TargetRow);
						if (StyleNameColumn && StyleSetColumn)
						{
							if (const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle(StyleSetColumn->StyleSetName))
							{
								if (const FSlateBrush* Brush = Style->GetBrush(StyleNameColumn->Name))
								{
									return Brush;
								}
							}
						}
						return FAppStyle::GetBrush("NoBrush");
					})
		];

	return IconWidget;
}

TConstArrayView<const UScriptStruct*> FSlateIconWidgetConstructor::GetAdditionalColumnsList() const
{
	static TTypedElementColumnTypeList<FSlateIconWidgetTag> Columns;
	return Columns;
}

FSlateStylePreviewWidgetConstructor::FSlateStylePreviewWidgetConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FSlateStylePreviewWidgetConstructor::CreateWidget(IEditorDataStorageProvider* DataStorage,
	IEditorDataStorageUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	UE::Editor::DataStorage::FAttributeBinder Binder(TargetRow, DataStorage);

	FName* StyleSet = MatchedDynamicTemplates.Find(FSlateStyleSetTag::StaticStruct());
	
	return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			.AutoWidth()
			[
				SNew(SBox)
				.MaxDesiredHeight(16.0f)
				.MaxDesiredWidth(16.0f)
				[
					SNew(SImage)
					.Image_Lambda([DataStorage, TargetRow, StyleSet]()
					{
						const FNameColumn* StyleNameColumn = DataStorage->GetColumn<FNameColumn>(TargetRow);

						if (StyleNameColumn && StyleSet)
						{
							if(const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle(*StyleSet))
							{
								if(const FSlateBrush* Brush = Style->GetBrush(StyleNameColumn->Name))
								{
									return Brush;
								}
							}
						}
						return FAppStyle::GetBrush("NoBrush");
					})
				]
			]
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			.Padding(5.0f, 0.0f, 0.0f, 0.0f)
			.AutoWidth()
			[
				SNew(STextBlock)
				.Text(Binder.BindText(&FNameColumn::Name))
			];
	
}
