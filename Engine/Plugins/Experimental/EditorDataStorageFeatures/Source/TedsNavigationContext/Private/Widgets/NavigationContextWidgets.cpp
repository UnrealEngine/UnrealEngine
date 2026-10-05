// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/NavigationContextWidgets.h"

#include "NavigationPurposes.h"
#include "TedsNavigationContext.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Internationalization/Text.h"
#include "Layout/ArrangedChildren.h"
#include "TedsNavigationContextColumns.h"
#include "TedsNavigationContextStyle.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TedsSlateMetaData.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/NavigationBreadcrumbWell.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NavigationContextWidgets)

#define LOCTEXT_NAMESPACE "NavigationHistoryWidget"

FNavigationContextPaneConstructor::FNavigationContextPaneConstructor()
	: Super(FNavigationContextPaneConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FNavigationContextPaneConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	
	// In this case, the navigation context _is_ the owning scope.
	DataStorage->CreateRelation(
		DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName),
		WidgetRow,
		TargetRow
	);

	return SNew(NavigationContext::SNavigationPane)
		.DataStorage(DataStorage)
		.DataStorageUi(DataStorageUi)
		.Row(TargetRow)
		.AddMetaData(MakeShared<FSlateTedsRowMetaData>(WidgetRow));
}

FNavigationContextBarConstructor::FNavigationContextBarConstructor()
	: Super(FNavigationContextBarConstructor::StaticStruct())
{
}

TSharedPtr<SWidget> FNavigationContextBarConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;

	return SNew(NavigationContext::SNavigationBar)
		.DataStorage(DataStorage)
		.Row(TargetRow);
}

FNavigationContextContentConstructor::FNavigationContextContentConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FNavigationContextContentConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage::NavigationContext;
	return SNew(SNavigationContent)
		.DataStorage(DataStorage)
		.DataStorageUi(DataStorageUi)
		.Row(TargetRow);
}

namespace UE::Editor::DataStorage::NavigationContext
{

void SNavigationPane::Construct(const FArguments& InArgs)
{	
	IUiProvider* DataStorageUi = InArgs._DataStorageUi ? InArgs._DataStorageUi : GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
	
	if (!InArgs._DataStorage || !DataStorageUi || !InArgs._DataStorage->IsRowAvailable(InArgs._Row))
	{
		return;
	}
	
	DataStorage = InArgs._DataStorage;
	ContextRow = InArgs._Row;
	
	TSharedPtr<SWidget> BarWidget = DataStorageUi->ConstructWidget(
		DataStorageUi->FindPurpose(FPurposes::NavigationBarID),
		IUiProvider::EMatchApproach::LongestMatch,
		InArgs._Row,
		FMetaDataView()
	);
	
	TSharedPtr<SWidget> ContentWidget = DataStorageUi->ConstructWidget(
		DataStorageUi->FindPurpose(FPurposes::NavigationContentID),
		IUiProvider::EMatchApproach::LongestMatch,
		InArgs._Row,
		FMetaDataView()
	);
	
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			BarWidget.IsValid() ? BarWidget.ToSharedRef() : SNullWidget::NullWidget
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			ContentWidget.IsValid() ? ContentWidget.ToSharedRef() : SNullWidget::NullWidget
		]
	];
}

FReply SNavigationPane::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::ThumbMouseButton)
	{
		FNavigationController Controller(DataStorage, ContextRow);
		if (Controller.CanGoBack())
		{
			Controller.GoBack();
			return FReply::Handled();
		}
	}
	else if (MouseEvent.GetEffectingButton() == EKeys::ThumbMouseButton2)
	{
		FNavigationController Controller(DataStorage, ContextRow);
		if (Controller.CanGoForward())
		{
			Controller.GoForward();
			return FReply::Handled();
		}
	}
	
	return SCompoundWidget::OnMouseButtonDown(MyGeometry, MouseEvent);
}

FReply SNavigationPane::OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent)
{
	// Quick clicks with the thumb buttons trigger a double click event that also needs to trigger navigation
	if (InMouseEvent.GetEffectingButton() == EKeys::ThumbMouseButton)
	{
		FNavigationController Controller(DataStorage, ContextRow);
		if (Controller.CanGoBack())
		{
			Controller.GoBack();
			return FReply::Handled();
		}
	}
	else if (InMouseEvent.GetEffectingButton() == EKeys::ThumbMouseButton2)
	{
		FNavigationController Controller(DataStorage, ContextRow);
		if (Controller.CanGoForward())
		{
			Controller.GoForward();
			return FReply::Handled();
		}
	}
	
	return SCompoundWidget::OnMouseButtonDoubleClick(InMyGeometry, InMouseEvent);
}

void SNavigationBar::Construct(const FArguments& InArgs)
{
	DataStorage = InArgs._DataStorage;
	ContextRow = InArgs._Row;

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
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(&Style->HistoryButtonStyle)
					.ToolTipText(LOCTEXT("NavBack", "Go Back"))
					.IsEnabled(this, &SNavigationBar::CanGoBack)
					.OnClicked(this, &SNavigationBar::OnGoBack)
					[
						SNew(SImage)
						.Image(&Style->BackwardHistoryBrush)
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(&Style->HistoryButtonStyle)
					.ToolTipText(LOCTEXT("NavForward", "Go Forward"))
					.IsEnabled(this, &SNavigationBar::CanGoForward)
					.OnClicked(this, &SNavigationBar::OnGoForward)
					[
						SNew(SImage)
						.Image(&Style->ForwardHistoryBrush)
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1)
			.Padding(FMargin(4.0f, 0.0f))
			[
				SAssignNew(BreadcrumbScrollBox, SScrollBox)
				.Orientation(Orient_Horizontal)
				.ScrollBarThickness(FVector2f(2.f, 2.f))
			]
		]
	];
	
	// Add slot after the fact so that any initial scroll request can route to a constructed scroll box.
	BreadcrumbScrollBox->AddSlot()
	[
		SNew(SBreadcrumbWell, DataStorage)
		.Row(ContextRow)
		.OnSelectedBreadcrumbChanged(this, &SNavigationBar::OnSelectedBreadcrumbChanged)
	];
}

void SNavigationBar::OnSelectedBreadcrumbChanged(const TSharedPtr<SBreadcrumb>& InBreadcrumb)
{
	if (BreadcrumbScrollBox && InBreadcrumb)
	{
		BreadcrumbScrollBox->ScrollDescendantIntoView(InBreadcrumb, true, EDescendantScrollDestination::IntoView, 40.f);
	}
}

bool SNavigationBar::CanGoBack() const
{
	FNavigationController Controller(DataStorage, ContextRow);
	return Controller.CanGoBack();
}

bool SNavigationBar::CanGoForward() const
{
	FNavigationController Controller(DataStorage, ContextRow);
	return Controller.CanGoForward();
}

FReply SNavigationBar::OnGoBack()
{
	FNavigationController Controller(DataStorage, ContextRow);
	Controller.GoBack();

	return FReply::Handled();
}

FReply SNavigationBar::OnGoForward()
{
	FNavigationController Controller(DataStorage, ContextRow);
	Controller.GoForward();
	
	return FReply::Handled();
}

SNavigationContent::~SNavigationContent()
{
	if (DataStorage && DataStorage->IsRowAvailable(ContextRow))
	{
		if (FOnNavigationRowChangedColumn* Changed = DataStorage->GetColumn<FOnNavigationRowChangedColumn>(ContextRow))
		{
			Changed->OnRowChanged->RemoveAll(this);
		}
	}
}

void SNavigationContent::Construct(const FArguments& InArgs)
{
	DataStorage = InArgs._DataStorage;
	DataStorageUi = InArgs._DataStorageUi;
	ContextRow = InArgs._Row;
	
	if (!DataStorage || !DataStorageUi || !DataStorage->IsRowAvailable(ContextRow))
	{
		return;
	}
	
	if (FOnNavigationRowChangedColumn* Changed = DataStorage->GetColumn<FOnNavigationRowChangedColumn>(ContextRow))
	{
		Changed->OnRowChanged->AddSP(this, &SNavigationContent::OnChanged);
	}
	
	OnChanged(ContextRow);
}

void SNavigationContent::OnChanged(RowHandle Handle)
{
	if (FNavigationHistoryColumn* History = DataStorage->GetColumn<FNavigationHistoryColumn>(ContextRow))
	{
		if (History->Current != CurrentViewScopeRow)
		{
			CurrentViewScopeRow = History->Current;
			ChildSlot[ GetContentForCurrentScope() ];
		}
	}
}

TSharedRef<SWidget> SNavigationContent::GetContentForCurrentScope()
{
	if (!DataStorage->IsRowAvailable(CurrentViewScopeRow))
	{
		return SNullWidget::NullWidget;
	}
	
	const FNavigationViewScopeColumn* ViewScope = DataStorage->GetColumn<FNavigationViewScopeColumn>(CurrentViewScopeRow);
	if (!ViewScope)
	{
		return SNullWidget::NullWidget;
	}
	
	const RowHandle LocationRow = ViewScope->CurrentLocation;
	if (!DataStorage->IsRowAvailable(LocationRow))
	{
		return SNullWidget::NullWidget;
	}
	
	const RowHandle ViewRow = GetViewRelationshipRowForLocation(DataStorage, ContextRow, LocationRow);
	if (!DataStorage->IsRowAvailable(ViewRow))
	{
		return SNullWidget::NullWidget;
	}
	
	struct FValidatedPurpose
	{
		IUiProvider::FPurposeID Id;
		RowHandle Row = InvalidRowHandle;
	};
	
	const FValidatedPurpose TargetPurpose = [this]() -> FValidatedPurpose
	{
		if (const FNavigationTargetPurposeColumn* PurposeColumn = DataStorage->GetColumn<FNavigationTargetPurposeColumn>(ContextRow))
		{
			RowHandle Row = DataStorageUi->FindPurpose(PurposeColumn->TargetPurpose);
			if (DataStorage->IsRowAvailable(Row))
			{
				return {
					.Id = PurposeColumn->TargetPurpose,
					.Row = Row
				};
			}
		}
		
		IUiProvider::FPurposeID Id = DataStorageUi->GetGeneralWidgetPurposeID();
		return {
			.Id = Id,
			.Row = DataStorageUi->FindPurpose(Id) 
		};
	}();
	
	// Use any existing widgets
	if (TSharedPtr<SWidget> Cache = ViewWidgets.FindRef(ViewRow))
	{
		return Cache.ToSharedRef();
	}
	
	const RelationTypeHandle RelationHandle = DataStorage->FindRelationType(ViewedByRelationName);
	if (!ensure(DataStorage->IsValidRelationType(RelationHandle)))
	{
		return SNullWidget::NullWidget;
	}
	
	const RowHandle TargetRow = DataStorage->GetRelationSubject(RelationHandle, LocationRow);
	if (!DataStorage->IsRowAvailable(TargetRow))
	{
		return SNew(STextBlock).Text(LOCTEXT("NoTargetMessage", "No Data Found"));
	}
	
	FMetaData ConstructorMetaData;
	ConstructorMetaData.AddImmutableData(FMetadataKeys::ViewRow, ViewRow);
	ConstructorMetaData.AddImmutableData(FMetadataKeys::LocationRow, LocationRow);
	
	TSharedPtr<SWidget> NewWidget = DataStorageUi->ConstructWidget(
		TargetPurpose.Row,
		IUiProvider::EMatchApproach::LongestMatch,
		TargetRow,
		FGenericMetaDataView(ConstructorMetaData)
	);
	
	if (!NewWidget)
	{
		UE_LOGF(LogTedsNavigationContext, Error, "Could not create a widget for %llu with purpose: %ls", TargetRow, *TargetPurpose.Id.ToString());
		return SNullWidget::NullWidget;
	}
	
	ViewWidgets.Add(ViewRow, NewWidget);
	
	return NewWidget.ToSharedRef();
}

}

#undef LOCTEXT_NAMESPACE
