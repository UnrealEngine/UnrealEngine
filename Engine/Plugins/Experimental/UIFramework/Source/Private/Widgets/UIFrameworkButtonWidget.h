// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/Button.h"
#include "Delegates/Delegate.h"
#include "Framework/Application/IInputProcessor.h"
#include "UIFrameworkButtonWidget.generated.h"

#define UE_API UIFRAMEWORK_API

class FUIFInputPreProcessor;

DECLARE_DELEGATE_RetVal(
	bool,
	FTrackedTouchEnded)

UCLASS(MinimalAPI)
class UUIFrameworkButtonWidget : public UButton
{
	GENERATED_BODY()

public:
	UE_API UUIFrameworkButtonWidget();

	// UWidget interface
	UE_API virtual TSharedRef<SWidget> RebuildWidget() override;
	UE_API virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	// End of UWidget interface

	FSimpleDelegate OnTouchLongPress;
	FSimpleDelegate OnTouchStarted;
	FSimpleDelegate OnTouchEnded;

protected:
	UE_API FReply SlateHandleTouchLongPress(const FPointerEvent& PointerEvent);
	UE_API FReply SlateHandleTouchStarted(const FPointerEvent& PointerEvent);
	UE_API FReply SlateHandleTouchEnded(const FPointerEvent& PointerEvent);

private:
	void StartTrackingTouch(int32 PointerIndex);
	void StopTrackingTouch();

	bool HandleTouchEnded();

private:
	/** Cached pointer to the underlying slate button owned by this UWidget */
	TSharedPtr<class SUIFrameworkButtonWidget> UIFButton;

	TSharedPtr<FUIFInputPreProcessor> InputPreProcessor;
	bool bTouchStarted = false;
	bool bLongPressActive = false;
};

class FUIFInputPreProcessor
	: public IInputProcessor
	, public TSharedFromThis<FUIFInputPreProcessor>
{
public:
	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
	virtual bool HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override;

	FTrackedTouchEnded& OnTrackedTouchEnded() { return OnTrackedTouchEndedDelegate; }

	void StartTrackingTouch(int32 Index);
	void StopTrackingTouch();

	int32 GetTrackedTouchIndex() const { return TrackedTouchIndex; }

private:
	int32 TrackedTouchIndex = INDEX_NONE;
	FTrackedTouchEnded OnTrackedTouchEndedDelegate;
};

#undef UE_API
