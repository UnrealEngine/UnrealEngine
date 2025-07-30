// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extensions/UIComponents/NavigationUIComponent.h"

#include "Blueprint/WidgetTree.h"
#include "CoreGlobals.h"
#include "Components/Widget.h"
#include "Slate/SObjectWidget.h"
#include "Types/ReflectionMetadata.h"

namespace UE::NavigationUIComponent::Private
{
	UUserWidget* FindUserWidget(TWeakPtr<SWidget> Widget)
	{
		// Find the outer user widget that contains this widget. 
		while(Widget.IsValid())
		{
			TSharedPtr<SWidget> PinnedWidget = Widget.Pin();
			if (PinnedWidget->GetWidgetClass().GetWidgetType() == SObjectWidget::StaticWidgetClass().GetWidgetType())
			{
				TSharedPtr<SObjectWidget> ObjectWidget = StaticCastSharedPtr<SObjectWidget>(PinnedWidget);
				return ObjectWidget->GetWidgetObject();
			}
		
			Widget = PinnedWidget->GetParentWidget();
		}
		return nullptr;
	}

	TSharedPtr<SWidget> GetNavigationWidget(TSharedPtr<SWidget> Widget)
	{
		// Special condition, get internal SWidget that will be focused/navigated. 
		// Otherwise, the outer SObject Widget will report that it is focusable, although the native widget is being focus
		if (Widget->GetType() == FName(TEXT("SObjectWidget")))
		{
			TSharedPtr<SObjectWidget> ObjectWidget = StaticCastSharedPtr<SObjectWidget>(Widget);
			if (UUserWidget* UserWidget = ObjectWidget->GetWidgetObject())
			{
				Widget = UserWidget->GetCachedWidget().ToSharedRef();

				TObjectPtr<UWidgetTree> WidgetTree = (UserWidget != nullptr) ? UserWidget->WidgetTree : nullptr;
				if(TObjectPtr<UWidget> RootWidget = (WidgetTree != nullptr) ? WidgetTree->RootWidget : nullptr)
				{
					Widget = RootWidget->GetCachedWidget().ToSharedRef();
				}
			}
		}

		return Widget;
	}
}

void UNavigationUIComponent::OnConstruct()
{
	TWeakObjectPtr<UWidget> OwningWidget = GetOwner();
	if (!ensure(OwningWidget.IsValid()))
	{
		return;
	}

	UUserWidget* OwningUserWidget = OwningWidget->GetTypedOuter<UUserWidget>();
	if (!ensure(OwningUserWidget))
	{
		return;
	}

	// Bind user provided functions to component delegates

	OnNavigationEnteredDelegate.BindUFunction(OwningUserWidget, OnNavigationEntered);
	OnNavigationExitedDelegate.BindUFunction(OwningUserWidget, OnNavigationExited);

	TSharedPtr<SWidget> Content = OwningUserWidget->GetCachedWidget();
	if (!Content.IsValid())
	{
		return;
	}

	NavigationTransitionMetadata = MakeShared<FNavigationTransitionMetadata>();
	NavigationTransitionMetadata->OnNavigationTransition.BindUObject(this, &UNavigationUIComponent::HandleNavigationTransition);

	if (TSharedPtr<SWidget> NavigationWidget = UE::NavigationUIComponent::Private::GetNavigationWidget(Content))
	{
		NavigationWidget->AddMetadata(NavigationTransitionMetadata.ToSharedRef());
	}
}

void UNavigationUIComponent::OnDestruct()
{
	OnNavigationEnteredDelegate.Clear();
	OnNavigationExitedDelegate.Clear();
}

void UNavigationUIComponent::HandleNavigationTransition(const FNavigationTransition& NavigationTransition)
{
	// Forward slate navigation transition to user provided functions via component delegates

	UUserWidget* OldFocusedWidgetObject = UE::NavigationUIComponent::Private::FindUserWidget(NavigationTransition.OldFocusedWidget);
	UUserWidget* NewFocusedWidgetObject = UE::NavigationUIComponent::Private::FindUserWidget(NavigationTransition.NewFocusedWidget);

	switch (NavigationTransition.Direction)
	{
		case ENavigationTransitionDirection::Incoming:
		{
			OnNavigationEnteredDelegate.ExecuteIfBound(NavigationTransition.Type, OldFocusedWidgetObject, NewFocusedWidgetObject);
			break;
		}
		case ENavigationTransitionDirection::Outgoing:
		{
			OnNavigationExitedDelegate.ExecuteIfBound(NavigationTransition.Type, OldFocusedWidgetObject, NewFocusedWidgetObject);
			break;
		}
	}
}
