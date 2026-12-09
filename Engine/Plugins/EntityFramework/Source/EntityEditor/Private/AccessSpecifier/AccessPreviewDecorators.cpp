// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AccessSpecifier/AccessPreviewDecorators.h"

#include "AccessSpecifier/VerseAccessPreview.h"
#include "Columns/VerseAccessSpecifierColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Styling/StyleDefaults.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AccessPreviewDecorators)

FVerseAccessPreviewMarkDecorator::FVerseAccessPreviewMarkDecorator()
	: FTedsDecoratorWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FVerseAccessPreviewMarkDecorator::CreateDecoratorWidget(
	TSharedPtr<SWidget> InChildWidget,
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	FTedsRowHandle DataRow,
	FTedsRowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::EntityEditor::AccessSpecifier;

	if (!InChildWidget.IsValid())
	{
		return InChildWidget;
	}

	// Every cell of a marked row is dimmed, but only the label column's cell is labelled
	const FTypedElementScriptStructTypeInfoColumn* CellColumn = DataStorage != nullptr
		? DataStorage->GetColumn<FTypedElementScriptStructTypeInfoColumn>(WidgetRow)
		: nullptr;
	const bool bIsLabelCell = CellColumn != nullptr && CellColumn->TypeInfo == FTypedElementLabelColumn::StaticStruct();

	TSharedRef<SWidget> Content = InChildWidget.ToSharedRef();
	if (bIsLabelCell)
	{
		// The cell keeps its own width but can still shrink and ellipsize the name, so the label stays right after it
		Content = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillContentWidth(/*InStretchCoefficient=*/ 0.f, /*InShrinkStretchCoefficient=*/ 1.f)
			.VAlign(VAlign_Center)
			[
				Content
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(4.f, 0.f, 0.f, 0.f))
			[
				SNew(STextBlock)
				// Follows the mark, which changes in place when only the mode does
				.Text(TAttribute<FText>::CreateLambda([DataStorage, WidgetRow]() -> FText
				{
					return DataStorage != nullptr ? GetAccessPreviewMarkLabel(*DataStorage, WidgetRow) : FText::GetEmpty();
				}))
				// Says why with the decision that marked the cell, which is kept up to date with the mark
				.ToolTipText(TAttribute<FText>::CreateLambda([DataStorage, WidgetRow]() -> FText
				{
					return DataStorage != nullptr ? GetAccessPreviewMarkToolTip(*DataStorage, WidgetRow) : FText::GetEmpty();
				}))
			];
	}

	// Labels and icons draw with the inherited foreground unless their row has a color of its own
	return SNew(SBorder)
		.BorderImage(FStyleDefaults::GetNoBrush())
		.Padding(0.f)
		.ForegroundColor(FSlateColor::UseSubduedForeground())
		[
			Content
		];
}

void UVerseAccessPreviewDecoratorFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;

	// Outliners mark the widget rows of cells their access preview marks, so only those cells are decorated. Registered on SceneOutliner.Cell,
	// which TEDS re-applies when the mark is added to or removed from a built cell. Only cells made by factories on that purpose are decorated.
	const FTedsRowHandle CellPurpose = DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "Cell", NAME_None).GeneratePurposeID());
	if (CellPurpose != FTedsRowHandle{})
	{
		DataStorageUi.RegisterDecoratorWidgetFactory<FVerseAccessPreviewMarkedColumn>(
			CellPurpose, FVerseAccessPreviewMarkDecorator::StaticStruct());
	}
}
