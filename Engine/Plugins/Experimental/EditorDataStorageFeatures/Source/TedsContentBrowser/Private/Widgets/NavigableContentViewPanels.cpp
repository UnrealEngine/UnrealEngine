// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigableContentViewPanels.h"

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "SContentSourceSearchPanel.h"
#include "SNavigableContentView.h"
#include "Widgets/SNullWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NavigableContentViewPanels)

#define LOCTEXT_NAMESPACE "NavigableContentViewPanels"

namespace TedsContentBrowser::Private
{
	// Returns the view of the panel of WidgetRow, from its FNavigableContentViewColumn
	static TSharedPtr<SNavigableContentView> FindPanelView(const UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle WidgetRow)
	{
		const FNavigableContentViewColumn* ViewColumn = DataStorage.GetColumn<FNavigableContentViewColumn>(WidgetRow);
		return ViewColumn ? ViewColumn->View.Pin() : nullptr;
	}
}

UE::Editor::DataStorage::IUiProvider::FPurposeID UNavigableContentViewPanelFactory::GetSearchPanelPurpose()
{
	using namespace UE::Editor::DataStorage;
	return IUiProvider::FPurposeInfo("ContentBrowser", "NavigableView", "Search").GeneratePurposeID();
}

void UNavigableContentViewPanelFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage;
	DataStorageUi.RegisterWidgetPurpose(IUiProvider::FPurposeInfo("ContentBrowser", "NavigableView", "Search",
		IUiProvider::EPurposeType::UniqueByName,
		LOCTEXT("SearchPanel_PurposeDescription", "The search box of the view of a content source")));
}

void UNavigableContentViewPanelFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	// No row conditions, because a panel shows the view, not a row
	DataStorageUi.RegisterWidgetFactory<FNavigableContentViewSearchPanelConstructor>(DataStorageUi.FindPurpose(GetSearchPanelPurpose()));
}

FNavigableContentViewSearchPanelConstructor::FNavigableContentViewSearchPanelConstructor()
	: FSimpleWidgetConstructor(StaticStruct())
{
}

TSharedPtr<SWidget> FNavigableContentViewSearchPanelConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	const TSharedPtr<SNavigableContentView> View = TedsContentBrowser::Private::FindPanelView(*DataStorage, WidgetRow);
	if (!View)
	{
		return SNullWidget::NullWidget;
	}
	return SNew(TedsContentBrowser::Private::SContentSourceSearchPanel, View.ToSharedRef());
}

#undef LOCTEXT_NAMESPACE
