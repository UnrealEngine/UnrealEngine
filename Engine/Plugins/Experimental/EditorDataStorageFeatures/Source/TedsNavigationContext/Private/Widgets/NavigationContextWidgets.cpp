// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/NavigationContextWidgets.h"

#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Internationalization/Text.h"
#include "Layout/ArrangedChildren.h"
#include "TedsNavigationContextColumns.h"
#include "TedsNavigationContextStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/NavigationBreadcrumbWell.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NavigationContextWidgets)

#define LOCTEXT_NAMESPACE "NavigationHistoryWidget"

FNavigationContextBarConstructor::FNavigationContextBarConstructor()
	: Super(FNavigationContextBarConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FNavigationContextBarConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	return SNew(NavigationContext::SNavigationBar, DataStorage)
		.Row(TargetRow);
}

namespace UE::Editor::DataStorage::NavigationContext
{

void SNavigationBar::Construct(const FArguments& InArgs, ICoreProvider* InDataStorage)
{
	HistoryRow = InArgs._Row;
	DataStorage = InDataStorage;

	Style = InArgs._Style ? InArgs._Style : &FTedsNavigationContextStyle::GetNavigationBarStyle();

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(&Style->BackgroundBrush)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				// Ideally these are handled via actual toolmenus? Something similar?
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.Text(INVTEXT("<"))
					.ToolTipText(LOCTEXT("NavBack", "Go Back"))
					.IsEnabled(this, &SNavigationBar::CanGoBack)
					.OnClicked(this, &SNavigationBar::OnGoBack)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SButton)
					.Text(INVTEXT(">"))
					.ToolTipText(LOCTEXT("NavForward", "Go Forward"))
					.IsEnabled(this, &SNavigationBar::CanGoForward)
					.OnClicked(this, &SNavigationBar::OnGoForward)
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1)
			.Padding(FMargin(4.0f, 0.0f))
			[
				SNew(SBreadcrumbWell, DataStorage)
				.Row(HistoryRow)
			]
		]
	];
}

bool SNavigationBar::CanGoBack() const
{
	FNavigationController Controller(DataStorage, HistoryRow);
	return Controller.CanGoBack();
}

bool SNavigationBar::CanGoForward() const
{
	FNavigationController Controller(DataStorage, HistoryRow);
	return Controller.CanGoForward();
}

FReply SNavigationBar::OnGoBack()
{
	FNavigationController Controller(DataStorage, HistoryRow);
	Controller.GoBack();

	return FReply::Handled();
}

FReply SNavigationBar::OnGoForward()
{
	FNavigationController Controller(DataStorage, HistoryRow);
	Controller.GoForward();
	
	return FReply::Handled();
}

}

#undef LOCTEXT_NAMESPACE
