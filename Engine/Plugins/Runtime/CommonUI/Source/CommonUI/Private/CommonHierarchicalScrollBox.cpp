// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CommonHierarchicalScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "SCommonHierarchicalScrollBox.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CommonHierarchicalScrollBox)

/////////////////////////////////////////////////////
// UCommonHierarchicalScrollBox

UCommonHierarchicalScrollBox::UCommonHierarchicalScrollBox(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SetAnimateWheelScrolling(true);
}

TSharedRef<SWidget> UCommonHierarchicalScrollBox::RebuildWidget()
{
	MyScrollBox = SNew(SCommonHierarchicalScrollBox)
		.Style(&GetWidgetStyle())
		.ScrollBarStyle(&GetWidgetBarStyle())
		.Orientation(GetOrientation())
		.ConsumeMouseWheel(GetConsumeMouseWheel())
		.NavigationDestination(GetNavigationDestination())
		.NavigationScrollPadding(GetNavigationScrollPadding())
		.OnUserScrolled(BIND_UOBJECT_DELEGATE(FOnUserScrolled, SlateHandleUserScrolled))
		.ScrollWhenFocusChanges(GetScrollWhenFocusChanges())
		.BackPadScrolling(IsBackPadScrolling())
		.FrontPadScrolling(IsFrontPadScrolling())
		.ScrollAnimationInterpSpeed(GetScrollAnimationInterpolationSpeed())
		.WheelScrollMultiplier(GetWheelScrollMultiplier())
		.EnableTouchScrolling(GetIsTouchScrollingEnabled())
		.ConsumePointerInput(GetConsumePointerInput())
		.ScrollbarDisabledVisibility(UWidget::ConvertSerializedVisibilityToRuntime(GetScrollbarDisabledVisibility()))
		.OnScrollBarVisibilityChanged(BIND_UOBJECT_DELEGATE(FOnScrollBarVisibilityChanged, SlateHandleScrollBarVisibilityChanged))
		.OnFocusReceived(BIND_UOBJECT_DELEGATE(FOnScrollBoxFocusReceived, SlateHandleFocusReceived))
		.OnFocusLost(BIND_UOBJECT_DELEGATE(FOnScrollBoxFocusLost, SlateHandleFocusLost))
		.OnFocusChanging(BIND_UOBJECT_DELEGATE(FOnScrollBoxFocusChanging, SlateHandleFocusChanging))
		.AnimateWheelScrolling(IsAnimateWheelScrolling());

	for ( UPanelSlot* PanelSlot : Slots )
	{
		if ( UScrollBoxSlot* TypedSlot = Cast<UScrollBoxSlot>(PanelSlot) )
		{
			TypedSlot->Parent = this;
			TypedSlot->BuildSlot(MyScrollBox.ToSharedRef());
		}
	}
	
	return MyScrollBox.ToSharedRef();
}
