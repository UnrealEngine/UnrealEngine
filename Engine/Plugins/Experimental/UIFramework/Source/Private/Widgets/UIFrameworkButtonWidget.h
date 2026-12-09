// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/Button.h"
#include "Delegates/Delegate.h"
#include "Framework/Application/IInputProcessor.h"
#include "Containers/Ticker.h"
#include "Input/UIActionBindingHandle.h"
#include "Styling/SlateBrush.h"
#include "UIFrameworkButtonWidget.generated.h"

#define UE_API UIFRAMEWORK_API

class FUIFInputPreProcessor;
class FUIFTouchInputPreProcessor;
struct FInputActionValue;

DECLARE_DELEGATE_RetVal(
	bool,
	FTrackedTouchEnded)

DECLARE_DELEGATE_TwoParams(
	FTrackedTouchClaimChanged,
	int32,
	bool)

class UInputAction;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPlayerController;
class UWidget;

UCLASS(MinimalAPI)
class UUIFrameworkButtonWidget : public UButton
{
	GENERATED_BODY()

public:
	UE_API UUIFrameworkButtonWidget();

	// UWidget interface
	UE_API virtual TSharedRef<SWidget> RebuildWidget() override;
	UE_API virtual void OnWidgetRebuilt() override;
	UE_API virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	UE_API virtual APlayerController* GetOwningPlayer() const override;
	// End of UWidget interface

	bool IsTriggeringInputActionActive() const;

	UFUNCTION(BlueprintCallable, Category = "Button|Input")
	void SetTriggeringEnhancedInputAction(UInputAction* InInputAction);

	/** Meant to be set once, before the button is used. Cancels a hold running when it changes. */
	UFUNCTION(BlueprintCallable, Category = "Button|Hold")
	void SetHoldDuration(float InHoldDuration);

	FSimpleDelegate OnTouchLongPress;
	FSimpleDelegate OnTouchStarted;
	FSimpleDelegate OnTouchEnded;

	FOnButtonClickedEvent OnTriggered;

	/**
	 * Reports a hold ending without completing. A hold that completes reports through OnClicked, and one beginning
	 * reports through OnPressed.
	 *
	 * Single-cast, and rebound by UUIFrameworkCustomButtonWidget on every rebuild, so anything else that binds it on
	 * a custom button is replaced the next time that happens.
	 */
	FSimpleDelegate OnHoldInterrupted;

protected:
	UE_API FReply SlateHandleTouchLongPress(const FPointerEvent& PointerEvent);
	UE_API FReply SlateHandleTouchStarted(const FPointerEvent& PointerEvent);
	UE_API FReply SlateHandleTouchEnded(const FPointerEvent& PointerEvent);

private:

	/**
	 * Whether activating this button takes a hold rather than a click.
	 *
	 * The other input methods activate on the press itself, or on a release with no press, and a hold cannot sit in
	 * front of either, so the button only holds while all three are left at their defaults.
	 */
	bool RequiresHold() const;

	UFUNCTION()
	void HandleButtonClicked();

	// The slate button's own press, release and click, taken here first. A hold is timed between the press and the
	// release, and the click the base class makes is withheld until one completes.
	void HandleSlatePressed();
	void HandleSlateReleased();
	FReply HandleSlateClicked();

	/**
	 * Starts timing a hold, and returns whether one was started.
	 *
	 * bFromAction marks one the triggering input action began, rather than a press of the button itself.
	 */
	bool BeginHold(bool bFromAction);

	/** Abandons a running hold without activating, and reports it as interrupted. Does nothing when none is running. */
	void CancelHold();

	/**
	 * Drops a running hold without reporting anything.
	 *
	 * For teardown, which reaches here from BeginDestroy: reporting an interruption there would run blueprint on
	 * objects already being collected.
	 */
	void StopHold();

	/** Advances the hold, and activates the button once it reaches the end. */
	bool AdvanceHold(float DeltaTime);

	void SetHoldProgress(float Progress);

	void UpdateHoldProgressVisibility();

	/** Makes the per-button copy of ProgressMaterial and gives it to the brush. Safe to call repeatedly. */
	void EnsureProgressMaterial();

	void HandleUIActionBindingFired();

	void ExecuteTriggeredInput();

	/** Seconds the triggering action's own hold trigger asks for, or zero when it has none. */
	float GetTriggeringInputActionHoldTime() const;

	/** The hold length in effect: the triggering input action's where there is one, this button's otherwise. */
	float GetEffectiveHoldDuration() const;

	void BindTriggeringInputActionToClick();
	void UnbindTriggeringInputActionToClick();

	void StartTrackingTouch(int32 PointerIndex);
	void StopTrackingTouch();

	bool HandleTouchEnded();
	bool HandleTouch();

	/**
	 * Runs the hold for a touch the button cannot receive itself, which a touch control layer above it takes.
	 *
	 * Only such a touch is reported as claimed. One that reaches the button runs its hold from the ordinary press.
	 */
	void HandleTouchClaimChanged(int32 PointerIndex, bool bClaimed);

	void HandleEnhancedInputTriggered(const FInputActionValue& Value);

	bool CanTriggerInputAction() const;

	// The action's own evaluation of a hold. Started opens the progress display, Triggered is the activation
	// whenever enhanced input decides it is, and Canceled means the player let go before it got there.
	void HandleEnhancedInputStarted();
	void HandleEnhancedInputCanceled();
	void HandleEnhancedInputCompleted();

	/** Reports a hold that began without the button being pressed as a press, so that the two read alike. */
	void ReportHoldPressed();

protected:
	/** Binding it is what makes the key reach the button, so every write goes through the setter. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite,
		Setter = SetTriggeringEnhancedInputAction,
		BlueprintSetter = SetTriggeringEnhancedInputAction,
		Category = Input)
	TObjectPtr<UInputAction> TriggeringInputAction;

	/**
	 * Seconds the button must be held before it activates, or zero to activate on the click.
	 *
	 * Consulted only for a button with no Triggering Input Action. One that has an action holds on that action's
	 * terms instead, for the pointer as much as the key, and holds not at all when the action carries no hold
	 * trigger of its own, so this value has no effect there.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Setter, BlueprintSetter = SetHoldDuration, Category = Hold,
		meta = (ClampMin = "0.0"))
	float HoldDuration = 0.f;

	/**
	 * Drawn over the button's full bounds whenever the button holds, including at rest, so that the material decides
	 * how it looks when nothing is being held rather than appearing and disappearing under it.
	 *
	 * A Common Action Widget inside the button draws the hold through its own progress material, around the key it
	 * shows. Leaving this unset leaves that one to it; setting both draws both.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Hold)
	TObjectPtr<UMaterialInterface> ProgressMaterial;

	/**
	 * Scalar parameter on ProgressMaterial that the hold drives from 0 to 1.
	 *
	 * The material has to expose it under this name, or the hold runs with nothing to show for it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = Hold)
	FName ProgressParameterName = FName("Progress");

private:
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> ProgressMaterialInstance;

	/** Carries ProgressMaterialInstance to the image drawn over the button. */
	FSlateBrush HoldProgressBrush;

	/** Draws HoldProgressBrush over the button. Built for any button with a ProgressMaterial, and collapsed while it does not hold. */
	TSharedPtr<class SImage> MyHoldProgressImage;

	/** Cached pointer to the underlying slate button owned by this UWidget */
	TSharedPtr<class SUIFrameworkButtonWidget> UIFButton;

	FUIActionBindingHandle TriggeringBindingHandle;

	// Only bound for a holding button, which follows the action's own hold rather than timing one itself.
	uint32 EnhancedInputStartedBindingHandle = 0;
	uint32 EnhancedInputCanceledBindingHandle = 0;

	FTSTicker::FDelegateHandle HoldTickerHandle;

	float ElapsedHoldTime = 0.f;

	/** Seconds the running hold fills over: HoldDuration, or what the action's hold trigger asks for. */
	float HoldTargetTime = 0.f;

	/**
	 * Whether the action's own hold trigger is timing the running hold, so it decides when the button activates.
	 *
	 * True for every hold the action begins, and for a pointer hold when the action carries a hold trigger and is
	 * mapped: such a press feeds the action for as long as it lasts, so enhanced input times the two the same way.
	 */
	bool bHoldDisplayOnly = false;

	/** Whether the triggering action began the running hold, rather than a press of the button itself. */
	bool bHoldFromAction = false;

	/**
	 * The touch whose claim began the running hold, so that another finger's claim ending cannot end it.
	 *
	 * Only the claim path records it. Any touch ending on the button itself still ends the hold.
	 */
	int32 HoldTouchPointerIndex = INDEX_NONE;

	/**
	 * Whether the pointer was over the button when the running hold began, in which case leaving ends the hold.
	 *
	 * Set for any press of the button itself, so an accept key hold with the cursor resting on the button ends on
	 * cursor movement too. Never set for a hold the action begins.
	 */
	bool bHoldBeganHovered = false;

	TSharedPtr<FUIFInputPreProcessor> InputPreProcessor;
	TSharedPtr<FUIFTouchInputPreProcessor> TouchInputPreProcessor;
	uint32 EnhancedInputBindingHandle = 0;
	uint32 EnhancedInputCompletedBindingHandle = 0;

	/**
	 * Whether the action has already activated the button during the press it is still in.
	 *
	 * A trigger reporting every tick it is held, which a bare action and a hold trigger left at its default
	 * both do, would otherwise activate the button once per tick. A button that holds is already covered: the
	 * first report ends the hold, and the rest find none running.
	 */
	bool bActionActivatedThisPress = false;
	bool bTouchStarted = false;
	bool bLongPressActive = false;
};

/**
 * Detects long-press on a button
 */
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

/** 
 * Detects taps on a button
 */
class FUIFTouchInputPreProcessor
	: public IInputProcessor
	, public TSharedFromThis<FUIFTouchInputPreProcessor>
{
public:
	FUIFTouchInputPreProcessor();
	virtual ~FUIFTouchInputPreProcessor() override;
	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override;
	virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override;
	virtual bool HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override;

	FTrackedTouchEnded& OnTrackedTouchEnded() { return OnTrackedTouchEndedDelegate; }

	/** Reports a claim only for a touch the target cannot receive, and every release of one, whatever ends it. */
	FTrackedTouchClaimChanged& OnTrackedTouchClaimChanged() { return OnTrackedTouchClaimChangedDelegate; }

	void SetTargetWidget(TWeakPtr<SWidget> InWidget);
	void SetOwningWidget(const UWidget* InWidget);

	void StartTrackingTouch();
	void StopTrackingTouch();

private:

	bool IsInputHittingWidget(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent);

	/** Whether one of WidgetClassesToIgnore takes the touch rather than the target, judged without changing the hit test grid. */
	bool IsTouchTakenByIgnoredLayer(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) const;

	/** Whether the widget is the root of a user widget whose class is in WidgetClassesToIgnore. */
	bool IsIgnoredLayer(const TSharedRef<SWidget>& Widget) const;

	void SetTouchClaim(int32 PointerIndex, bool bClaimed) const;
	void ReleaseAllTouchClaims();

	FTrackedTouchEnded OnTrackedTouchEndedDelegate;

	FTrackedTouchClaimChanged OnTrackedTouchClaimChangedDelegate;

	TWeakPtr<SWidget> TargetWidget;

	TWeakObjectPtr<const UWidget> OwningWidget;

	TArray<int32> TouchClaimedPointerIndices;

	TArray<FSoftObjectPath> WidgetClassesToIgnore;
};

#undef UE_API
