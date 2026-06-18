//  Copyright Epic Games, Inc. All Rights Reserved.

#include "DetailsItemStatusWidget.h"

#include "Components/HorizontalBox.h"
#include "SSimpleComboButton.h"
#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "Overrides/PropertyStateChangeMonitor.h"
#include "Styling/StyleColors.h"
#include "UObject/OverridableManager.h"
#include "Widgets/Images/SImage.h"

#define LOCTEXT_NAMESPACE "DetailsItemStatusWidget"

namespace DetailsItemStatusWidget::Private
{	
	// This is broken out to an explicit struct instead of a bound lambda since it is bound to a slate attribute
	// that is used to determine if the widget needs to be repainted.
	// Should show up with more readable debug symbols than a lambda
	// NOTE: The performance could be improved if the WatchHandle could kick the slate widget to invalidate
	// so price is not paid in the slate Prepass
	struct ChangeIdGetter
	{
		const UE::Editor::DataStorage::ICoreProvider* DataStorage;
		UE::Editor::DataStorage::RowHandle Row;
		uint64 operator()() const
		{
			if (const FPropertyState_ChangeId* Column = DataStorage->GetColumn<FPropertyState_ChangeId>(Row))
			{
				return Column->ChangeId;
			}
			return uint64(0);
		}
	};
}

SLATE_IMPLEMENT_WIDGET(SDetailsItemStatusWidget)

void SDetailsItemStatusWidget::PrivateRegisterAttributes(FSlateAttributeInitializer& AttributeInitializer)
{
	// If the Data's ChangeId changes, refresh the child SImage to reflect the new style.
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION(AttributeInitializer, ChangeId, EInvalidateWidgetReason::None)
		.OnValueChanged(FSlateAttributeDescriptor::FAttributeValueChangedDelegate::CreateLambda([](SWidget& Widget)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ChangeIdChanged)
			SDetailsItemStatusWidget* StatusWidget = static_cast<SDetailsItemStatusWidget*>(&Widget);

			// OnValueChanged runs while the attribute list is locked. Refreshing the SImage inline can
			// touch that locked list, so defer it to a one-shot timer that runs after the lock is released.
			// The IsValid check avoids stacking a new timer each time ChangeId changes.
			if (!StatusWidget->RefreshTimerHandle.IsValid())
			{
				StatusWidget->RefreshTimerHandle = StatusWidget->RegisterActiveTimer(0.0f,
					FWidgetActiveTimerDelegate::CreateSP(StatusWidget, &SDetailsItemStatusWidget::HandleRefreshTimer));
			}
		}));
}


SDetailsItemStatusWidget::SDetailsItemStatusWidget()
	: WidgetStyle(nullptr)
	, ChangeId(*this)
	, DefaultWidgetStyle(nullptr)
{
	SetCanTick(false);
}

SDetailsItemStatusWidget::~SDetailsItemStatusWidget()
{
	// Explicitly destroy the watch token to unregister it
	// Not required - but explicit makes it obvious where this occurs
	WatchToken = FPropertyStateChangeMonitor::FWatchToken();
};

void SDetailsItemStatusWidget::Construct(
	const FArguments& InArgs,
	const FDetailsItemStatusWidgetStyle& DefaultStyle,
	FPropertyStateChangeMonitor::FWatchToken&& InWatchToken,
	const FOnGetContent& InOnGetMenuContent)
{
	OnGetMenuContent = InOnGetMenuContent;
	WatchToken = MoveTemp(InWatchToken);
	DefaultWidgetStyle = &DefaultStyle;
	WidgetStyle = &DefaultStyle;

	LookupStyle = InArgs._LookupStyle;

	using namespace UE::Editor::DataStorage;
	const ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	if (WatchToken.GetWatchType() != FPropertyStateChangeMonitor::EWatchType::Invalid && DataStorage && DataStorage->IsRowAvailable(WatchToken.GetRow()))
	{
		using DelegateType = decltype(ChangeId)::FGetter;
		ChangeId.Bind(*this, DelegateType::CreateLambda(DetailsItemStatusWidget::Private::ChangeIdGetter
			{
				.DataStorage = DataStorage,
				.Row = WatchToken.GetRow()
			}));
	}

	ChildSlot
	[
		SAssignNew(Image, SImage)
	];

	RefreshImageState();
}

FReply SDetailsItemStatusWidget::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	return FReply::Handled();
}

void SDetailsItemStatusWidget::OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	SCompoundWidget::OnMouseEnter(MyGeometry, MouseEvent);

	RefreshImageState();
}

void SDetailsItemStatusWidget::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	SCompoundWidget::OnMouseLeave(MouseEvent);

	RefreshImageState();
}

FReply SDetailsItemStatusWidget::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}
	return HandleClick();
}

FReply SDetailsItemStatusWidget::HandleClick()
{
	// Create the overrides menu at the cursor location
	if (OnGetMenuContent.IsBound())
	{
		FSlateApplication::Get().PushMenu(
			SharedThis(this),
			FWidgetPath(),
			OnGetMenuContent.Execute(),
			FSlateApplication::Get().GetCursorPos(),
			FPopupTransitionEffect(FPopupTransitionEffect::TypeInPopup));
		return FReply::Handled();
	}
	
	return FReply::Unhandled();
}

EActiveTimerReturnType SDetailsItemStatusWidget::HandleRefreshTimer(double InCurrentTime, float InDeltaTime)
{
	RefreshTimerHandle.Reset();
	RefreshImageState();
	return EActiveTimerReturnType::Stop;
}

void SDetailsItemStatusWidget::RefreshImageState()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SDetailsItemStatusWidget::RefreshImageState);

	// Figure out what type of Icon we need
	const FDetailsItemStatusWidgetStyle* Style = nullptr;
	if (LookupStyle.IsBound())
	{
		Style = LookupStyle.Execute(WatchToken);
	}

	WidgetStyle = Style ? Style : DefaultWidgetStyle;

	if (IsHovered())
	{
		Image->SetImage(WidgetStyle->HoveredIcon);
		Image->SetColorAndOpacity(WidgetStyle->HoveredColor);
	}
	else
	{
		Image->SetImage(WidgetStyle->Icon);
		Image->SetColorAndOpacity(WidgetStyle->Color);
	}

	Image->SetToolTipText(WidgetStyle->Tooltip);
}

#undef LOCTEXT_NAMESPACE