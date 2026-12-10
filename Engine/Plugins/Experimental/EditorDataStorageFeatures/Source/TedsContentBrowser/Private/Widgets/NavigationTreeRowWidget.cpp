// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationTreeRowWidget.h"

#include "ContentBrowserItemWidgetFactory.h"
#include "ContentBrowserItemWidgets.h"
#include "TedsTableViewerUtils.h"
#include "ContentSources/Columns/ContentSourcesColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NavigationTreeRowWidget)

#define LOCTEXT_NAMESPACE "NavigationTreeRowWidget"

UE::Editor::DataStorage::IUiProvider::FPurposeID UNavigationTreeRowWidgetFactory::GetWidgetPurpose()
{
	using namespace UE::Editor::DataStorage;
	return IUiProvider::FPurposeInfo("ContentBrowser", "NavigationTreeRow", NAME_None).GeneratePurposeID();
}

void UNavigationTreeRowWidgetFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	DataStorageUi.RegisterWidgetPurpose(
		IUiProvider::FPurposeInfo("ContentBrowser", "NavigationTreeRow", NAME_None,
			IUiProvider::EPurposeType::UniqueByName,
			LOCTEXT("NavigationTreeRow_PurposeDescription", "Widget that displays a row in the navigation tree of a Content Browser content source")));
}

void UNavigationTreeRowWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	// No row conditions, because the navigable rows of a content source can have any columns
	DataStorageUi.RegisterWidgetFactory<FNavigationTreeRowWidgetConstructor>(DataStorageUi.FindPurpose(GetWidgetPurpose()));
}

FNavigationTreeRowWidgetConstructor::FNavigationTreeRowWidgetConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FNavigationTreeRowWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	if (!DataStorage->IsRowAvailable(TargetRow))
	{
		return SNullWidget::NullWidget;
	}

	FAttributeBinder TargetRowBinder(TargetRow, DataStorage);
	const RowHandle TableViewerRow = TableViewerUtils::GetTableViewerUiRow(DataStorage, WidgetRow);

	const FContentSourceViewParamsColumn* ViewParamsColumn = DataStorage->GetColumn<FContentSourceViewParamsColumn>(TableViewerRow);
	const FNavigationTreeFolderOpenColumn* FolderOpenColumn = DataStorage->GetColumn<FNavigationTreeFolderOpenColumn>(TableViewerRow);
	const TSharedPtr<const TFunction<bool(RowHandle)>> IsFolderOpen = FolderOpenColumn ? FolderOpenColumn->IsFolderOpen : nullptr;
	const FSlateColor FolderColor = ViewParamsColumn ? ViewParamsColumn->NavigableRowColor : FSlateColor::UseForeground();
	// The root is the All folder of SPathView, with the name which the view gives the root
	TSharedPtr<SWidget> Label;
	if (ViewParamsColumn && TargetRow == ViewParamsColumn->RootRow)
	{
		Label = SNew(STextBlock).Text(ViewParamsColumn->RootDisplayName);
	}
	else if (DataStorageUi)
	{
		Label = TedsContentBrowser::Private::ConstructItemLabelWidget(
			*DataStorage,
			*DataStorageUi,
			TargetRow,
			WidgetRow,
			TedsContentBrowser::Private::FItemLabelLook{
				.Font = FAppStyle::GetFontStyle("NormalFont"),
				.OnGetColor = FOnGetWidgetColorAndOpacity::CreateLambda([DataStorage, TargetRow]()
				{
					return DataStorage->HasColumns<FReadOnlyNavigableRowTag>(TargetRow)
						? FSlateColor::UseSubduedForeground()
						: FSlateColor::UseForeground();
				}) });
	}

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		// The padding of the folder icon of SAssetTreeItem
		.Padding(0.f, 0.f, 2.f, 0.f)
		[
			SNew(SImage)
			.Image_Lambda([IsFolderOpen, TargetRow]()
			{
				return FAppStyle::GetBrush((IsFolderOpen && (*IsFolderOpen)(TargetRow)) ? "Icons.FolderOpen" : "Icons.FolderClosed");
			})
			.ColorAndOpacity(TargetRowBinder.BindData(&FSlateColorColumn::Color, FolderColor))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			Label ? Label.ToSharedRef() : SNullWidget::NullWidget
		];
}

#undef LOCTEXT_NAMESPACE
