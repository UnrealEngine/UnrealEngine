// Copyright Epic Games, Inc. All Rights Reserved.

#include "UIFrameworkButtonWidget.h"

#include "SUIFrameworkButtonWidget.h"

#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UIFrameworkButtonWidget)

UUIFrameworkButtonWidget::UUIFrameworkButtonWidget()
{
	FButtonStyle TempStyle = GetStyle();
	TempStyle.NormalPadding = FMargin(0.0f);
	TempStyle.Normal.DrawAs = ESlateBrushDrawType::NoDrawType;
	TempStyle.Hovered.DrawAs = ESlateBrushDrawType::NoDrawType;
	TempStyle.Pressed.DrawAs = ESlateBrushDrawType::NoDrawType;
	SetStyle(TempStyle);
}

TSharedRef<SWidget> UUIFrameworkButtonWidget::RebuildWidget()
{	
	MyButton = UIFButton = SNew(SUIFrameworkButtonWidget)
		.OnTouchLongPressedDelegate(BIND_UOBJECT_DELEGATE(FOnTouch, SlateHandleTouchLongPress))
		.OnTouchStartedDelegate(BIND_UOBJECT_DELEGATE(FOnTouch, SlateHandleTouchStarted))
		.OnTouchEndedDelegate(BIND_UOBJECT_DELEGATE(FOnTouch, SlateHandleTouchEnded))
		.OnClicked(BIND_UOBJECT_DELEGATE(FOnClicked, SlateHandleClicked))
		.OnPressed(BIND_UOBJECT_DELEGATE(FSimpleDelegate, SlateHandlePressed))
		.OnReleased(BIND_UOBJECT_DELEGATE(FSimpleDelegate, SlateHandleReleased))
		.OnHovered_UObject(this, &ThisClass::SlateHandleHovered)
		.OnUnhovered_UObject(this, &ThisClass::SlateHandleUnhovered)
		.OnReceivedFocus_UObject(this, &ThisClass::SlateHandleOnReceivedFocus)
		.OnLostFocus_UObject(this, &ThisClass::SlateHandleOnLostFocus)
		.OnSlateButtonDragDetected(BIND_UOBJECT_DELEGATE(FOnDragDetected, SlateHandleDragDetected))
		.OnSlateButtonDragEnter(BIND_UOBJECT_DELEGATE(FOnDragEnter, SlateHandleDragEnter))
		.OnSlateButtonDragLeave(BIND_UOBJECT_DELEGATE(FOnDragLeave, SlateHandleDragLeave))
		.OnSlateButtonDragOver(BIND_UOBJECT_DELEGATE(FOnDragOver, SlateHandleDragOver))
		.OnSlateButtonDrop(BIND_UOBJECT_DELEGATE(FOnDrop, SlateHandleDrop))
		.ButtonStyle(&GetStyle())
		.ClickMethod(GetClickMethod())
		.TouchMethod(GetTouchMethod())
		.PressMethod(GetPressMethod())
		.IsFocusable(GetIsFocusable())
		.AllowDragDrop(bAllowDragDrop);

	if (GetChildrenCount() > 0)
	{
		Cast<UButtonSlot>(GetContentSlot())->BuildSlot(MyButton.ToSharedRef());
	}

	if (!InputPreProcessor)
	{
		InputPreProcessor = MakeShared<FUIFInputPreProcessor>();
		InputPreProcessor->OnTrackedTouchEnded().BindUObject(this, &UUIFrameworkButtonWidget::HandleTouchEnded);
	}

	return UIFButton.ToSharedRef();
}

void UUIFrameworkButtonWidget::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	UIFButton.Reset();

	if (InputPreProcessor)
	{
		InputPreProcessor->OnTrackedTouchEnded().Unbind();
		InputPreProcessor->StopTrackingTouch();
	}

	InputPreProcessor.Reset();
}

FReply UUIFrameworkButtonWidget::SlateHandleTouchLongPress(const FPointerEvent& PointerEvent)
{
	if (UIFButton)
	{
		bLongPressActive = true;
		OnTouchLongPress.ExecuteIfBound();
		return FReply::Handled();
	}

	return FReply::Unhandled();
}

FReply UUIFrameworkButtonWidget::SlateHandleTouchStarted(const FPointerEvent& PointerEvent)
{
	bTouchStarted = true;
	StartTrackingTouch(PointerEvent.GetPointerIndex());
	OnTouchStarted.ExecuteIfBound();

	return FReply::Unhandled();	// let the button content process the mouse down event too.
}

FReply UUIFrameworkButtonWidget::SlateHandleTouchEnded(const FPointerEvent& PointerEvent)
{
	return HandleTouchEnded() ? FReply::Handled() : FReply::Unhandled();
}

bool UUIFrameworkButtonWidget::HandleTouchEnded()
{
	const bool bShouldPreventClick = bLongPressActive;
	bTouchStarted = false;
	StopTrackingTouch();
	if (bLongPressActive)
	{
		OnTouchEnded.ExecuteIfBound();
		bLongPressActive = false;
	}
	return bShouldPreventClick;
}

void UUIFrameworkButtonWidget::StartTrackingTouch(int32 PointerIndex)
{
	if (InputPreProcessor)
	{
		InputPreProcessor->StartTrackingTouch(PointerIndex);
	}
}

void UUIFrameworkButtonWidget::StopTrackingTouch()
{
	if (InputPreProcessor)
	{
		InputPreProcessor->StopTrackingTouch();
	}
}

bool FUIFInputPreProcessor::HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetPointerIndex() == TrackedTouchIndex && MouseEvent.IsTouchEvent() && OnTrackedTouchEndedDelegate.IsBound())
	{
		return OnTrackedTouchEndedDelegate.Execute();
	}
	return false;
}

void FUIFInputPreProcessor::StartTrackingTouch(int32 Index)
{
	TrackedTouchIndex = Index;
	FSlateApplication::Get().RegisterInputPreProcessor(AsShared());
}

void FUIFInputPreProcessor::StopTrackingTouch()
{
	FSlateApplication::Get().UnregisterInputPreProcessor(AsShared());
	TrackedTouchIndex = INDEX_NONE;
}