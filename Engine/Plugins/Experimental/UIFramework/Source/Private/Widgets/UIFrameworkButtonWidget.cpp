// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UIFrameworkButtonWidget.h"

#include "SUIFrameworkButtonWidget.h"

#include "Algo/FindLast.h"
#include "CommonActivatableWidget.h"
#include "CommonInputTypeEnum.h"
#include "CommonUITypes.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "EnhancedPlayerInput.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"
#include "Input/CommonUIActionRouterBase.h"
#include "Input/CommonUIInputTypes.h"
#include "InputTriggers.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Slate/SObjectWidget.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SOverlay.h"
#include "TimerManager.h"
#include "UIFLog.h"
#include "UIFModule.h"
#include "UIFWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UIFrameworkButtonWidget)

TAutoConsoleVariable<bool> CVarUIFrameworkButtonInputActionTouchBehavior(
	TEXT("UIFramework.Button.EnableInputActionTouchBehavior"),
	true,
	TEXT("Enables touch-driven and physical-input-action behavior on UIFrameworkButtonWidget (UE-380009)."),
	ECVF_Default);

UUIFrameworkButtonWidget::UUIFrameworkButtonWidget()
{
	FButtonStyle TempStyle = GetStyle();
	TempStyle.NormalPadding = FMargin(0.0f);
	TempStyle.PressedPadding = FMargin(0.0f);
	TempStyle.Normal.DrawAs = ESlateBrushDrawType::NoDrawType;
	TempStyle.Hovered.DrawAs = ESlateBrushDrawType::NoDrawType;
	TempStyle.Pressed.DrawAs = ESlateBrushDrawType::NoDrawType;
	SetStyle(TempStyle);
}

TSharedRef<SWidget> UUIFrameworkButtonWidget::RebuildWidget()
{
	EnsureProgressMaterial();

	MyButton = UIFButton = SNew(SUIFrameworkButtonWidget)
		.OnTouchLongPressedDelegate(BIND_UOBJECT_DELEGATE(FOnTouch, SlateHandleTouchLongPress))
		.OnTouchStartedDelegate(BIND_UOBJECT_DELEGATE(FOnTouch, SlateHandleTouchStarted))
		.OnTouchEndedDelegate(BIND_UOBJECT_DELEGATE(FOnTouch, SlateHandleTouchEnded))
		.OnClicked(BIND_UOBJECT_DELEGATE(FOnClicked, HandleSlateClicked))
		.OnPressed(BIND_UOBJECT_DELEGATE(FSimpleDelegate, HandleSlatePressed))
		.OnReleased(BIND_UOBJECT_DELEGATE(FSimpleDelegate, HandleSlateReleased))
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

	OnClicked.AddUniqueDynamic(this, &UUIFrameworkButtonWidget::HandleButtonClicked);

	if (GetChildrenCount() > 0)
	{
		Cast<UButtonSlot>(GetContentSlot())->BuildSlot(MyButton.ToSharedRef());
	}

	if (!InputPreProcessor)
	{
		InputPreProcessor = MakeShared<FUIFInputPreProcessor>();
		InputPreProcessor->OnTrackedTouchEnded().BindUObject(this, &UUIFrameworkButtonWidget::HandleTouchEnded);
	}

	if (CVarUIFrameworkButtonInputActionTouchBehavior.GetValueOnGameThread() && TriggeringInputAction && !TouchInputPreProcessor)
	{
		TouchInputPreProcessor = MakeShared<FUIFTouchInputPreProcessor>();
		TouchInputPreProcessor->SetTargetWidget(MyButton.ToWeakPtr());
		TouchInputPreProcessor->SetOwningWidget(this);
		TouchInputPreProcessor->OnTrackedTouchEnded().BindUObject(this, &UUIFrameworkButtonWidget::HandleTouch);
		TouchInputPreProcessor->OnTrackedTouchClaimChanged().BindUObject(this, &UUIFrameworkButtonWidget::HandleTouchClaimChanged);
		TouchInputPreProcessor->StartTrackingTouch();
	}

	if (!ProgressMaterial)
	{
		return UIFButton.ToSharedRef();
	}

	// The progress sits over the button as a widget of its own rather than something the button paints, so it takes
	// no part in hit testing and the button stays a plain SButton. Built for any button with a material, because Hold
	// Duration can arrive after this runs, as a viewmodel binding does.
	TSharedRef<SWidget> Overlay = SNew(SOverlay)
		+ SOverlay::Slot()
		[
			UIFButton.ToSharedRef()
		]
		+ SOverlay::Slot()
		[
			SAssignNew(MyHoldProgressImage, SImage)
				.Image(&HoldProgressBrush)
		];

	UpdateHoldProgressVisibility();

	return Overlay;
}

void UUIFrameworkButtonWidget::UpdateHoldProgressVisibility()
{
	if (!MyHoldProgressImage.IsValid())
	{
		return;
	}

	// An empty brush is a white quad, not nothing, so the image stays collapsed until there is a material behind it.
	MyHoldProgressImage->SetVisibility(RequiresHold() && ProgressMaterialInstance ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
}

void UUIFrameworkButtonWidget::SetHoldDuration(float InHoldDuration)
{
	InHoldDuration = FMath::Max(InHoldDuration, 0.f);
	if (HoldDuration == InHoldDuration)
	{
		return;
	}

	// A running hold was timed and set up under the old value.
	CancelHold();

	const bool bRequiredHold = RequiresHold();
	HoldDuration = InHoldDuration;

	if (RequiresHold() == bRequiredHold)
	{
		return;
	}

	EnsureProgressMaterial();
	UpdateHoldProgressVisibility();

	// A holding button and a clicking one bind the triggering action differently, and binding otherwise only happens
	// after a rebuild.
	if (!IsDesignTime() && GetCachedWidget())
	{
		UnbindTriggeringInputActionToClick();
		BindTriggeringInputActionToClick();
	}
}

void UUIFrameworkButtonWidget::OnWidgetRebuilt()
{
	Super::OnWidgetRebuilt();
	if (UWorld* World = GetWorld())
	{
		FTimerManager& TimerManager = World->GetTimerManager();
		TimerManager.SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &UUIFrameworkButtonWidget::BindTriggeringInputActionToClick));
	}
}

void UUIFrameworkButtonWidget::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);

	// The slate button is going away mid-hold, and the material instance and its brush outlive it, so the fill
	// would come back part way up on the rebuilt button. Dropped rather than cancelled, because this path is also
	// reached from BeginDestroy and an interruption reported there would run blueprint during collection.
	StopHold();

	UnbindTriggeringInputActionToClick();
	UIFButton.Reset();
	MyHoldProgressImage.Reset();

	if (InputPreProcessor)
	{
		InputPreProcessor->StopTrackingTouch();
		InputPreProcessor->OnTrackedTouchEnded().Unbind();
	}

	InputPreProcessor.Reset();

	if (TouchInputPreProcessor)
	{
		TouchInputPreProcessor->StopTrackingTouch();
		TouchInputPreProcessor->OnTrackedTouchEnded().Unbind();
		TouchInputPreProcessor->OnTrackedTouchClaimChanged().Unbind();
	}

	TouchInputPreProcessor.Reset();
}

bool UUIFrameworkButtonWidget::RequiresHold() const
{
	return GetEffectiveHoldDuration() > 0.f
		&& GetClickMethod() == EButtonClickMethod::DownAndUp
		&& GetTouchMethod() == EButtonTouchMethod::DownAndUp
		&& GetPressMethod() == EButtonPressMethod::DownAndUp;
}

void UUIFrameworkButtonWidget::HandleSlatePressed()
{
	SlateHandlePressed();

	// The base class presses and releases on edges, so it has already worked out which input owns the button. A key
	// repeat or a second input part way through a hold reports nothing here.
	BeginHold(false);
}

void UUIFrameworkButtonWidget::HandleSlateReleased()
{
	SlateHandleReleased();

	// Only ends a hold that a press of the button began. One the action is running outlives a press that arrived
	// part way through it.
	if (!bHoldFromAction)
	{
		CancelHold();
	}
}

FReply UUIFrameworkButtonWidget::HandleSlateClicked()
{
	// A holding button is never activated by the click the base class makes on release. A completed hold calls
	// SlateHandleClicked itself, so activation still goes out the ordinary way.
	if (RequiresHold())
	{
		return FReply::Handled();
	}

	return SlateHandleClicked();
}

bool UUIFrameworkButtonWidget::BeginHold(bool bFromAction)
{
	if (!RequiresHold() || HoldTickerHandle.IsValid() || !CanTriggerInputAction())
	{
		return false;
	}

	// An action that holds times the button, whichever input started this. A pointer press is fed to the action
	// each tick from AdvanceHold, so its trigger reaches its threshold exactly as holding the key would.
	const float ActionHoldTime = GetTriggeringInputActionHoldTime();

	bHoldFromAction = bFromAction;
	// How long the hold lasts and who ends it are separate questions. Enhanced input can only end one for an
	// action it is tracking, so a hold against a mapping that is not applied is timed out here instead.
	bHoldDisplayOnly = bFromAction || (ActionHoldTime > 0.f && IsTriggeringInputActionActive());
	bHoldBeganHovered = !bFromAction && IsHovered();
	HoldTouchPointerIndex = INDEX_NONE;
	HoldTargetTime = GetEffectiveHoldDuration();
	ElapsedHoldTime = 0.f;
	SetHoldProgress(0.f);

	HoldTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UUIFrameworkButtonWidget::AdvanceHold));

	return true;
}

void UUIFrameworkButtonWidget::CancelHold()
{
	const bool bWasHolding = HoldTickerHandle.IsValid();

	StopHold();

	if (bWasHolding)
	{
		OnHoldInterrupted.ExecuteIfBound();
	}
}

void UUIFrameworkButtonWidget::StopHold()
{
	if (!HoldTickerHandle.IsValid())
	{
		return;
	}

	FTSTicker::GetCoreTicker().RemoveTicker(HoldTickerHandle);
	HoldTickerHandle.Reset();
	HoldTouchPointerIndex = INDEX_NONE;
	SetHoldProgress(0.f);
}

bool UUIFrameworkButtonWidget::AdvanceHold(float DeltaTime)
{
	// None of these says anything when it changes, so all are read again each tick rather than waited on: the button
	// or anything above it being disabled, the pointer dragged off a press it is still holding, and the action timing
	// the hold losing its mapping, after which nothing would report the end of the hold.
	const bool bPointerStillOver = !bHoldBeganHovered || IsHovered();
	if (!CanTriggerInputAction() || !bPointerStillOver || (bHoldDisplayOnly && !IsTriggeringInputActionActive()))
	{
		CancelHold();

		return false;
	}

	// Holding the button stands in for holding the action's key, so the action is actuated for as long as the
	// press lasts. Its hold trigger resets the moment that stops, so this cannot be done every other tick.
	if (bHoldDisplayOnly && !bHoldFromAction)
	{
		ExecuteTriggeredInput();
	}

	ElapsedHoldTime += DeltaTime;

	const float Progress = HoldTargetTime > 0.f ? FMath::Clamp(ElapsedHoldTime / HoldTargetTime, 0.f, 1.f) : 1.f;
	SetHoldProgress(Progress);

	// Enhanced input is timing this one and says when it is done, which can be a frame either side of the display
	// reaching the end. The fill waits there rather than activating on its own.
	if (bHoldDisplayOnly)
	{
		return true;
	}

	if (Progress < 1.f)
	{
		return true;
	}

	// Cleared before activating, so anything the activation opens or closes cannot see a hold still running.
	HoldTickerHandle.Reset();
	SetHoldProgress(0.f);

	SlateHandleClicked();

	return false;
}

void UUIFrameworkButtonWidget::SetHoldProgress(float Progress)
{
	// The material instance is collected in the same pass as this widget, which can reach here from BeginDestroy
	// after the instance has already released its render resources.
	if (!ProgressMaterialInstance || ProgressMaterialInstance->HasAnyFlags(RF_BeginDestroyed) || ProgressParameterName.IsNone())
	{
		return;
	}

	ProgressMaterialInstance->SetScalarParameterValue(ProgressParameterName, Progress);

	if (MyHoldProgressImage.IsValid())
	{
		// Need to invalidate the image manually as driving a material parameter leaves it looking unchanged to Slate
		MyHoldProgressImage->Invalidate(EInvalidateWidgetReason::Paint);
	}
}

void UUIFrameworkButtonWidget::EnsureProgressMaterial()
{
	// Already have an instance of the current ProgressMaterial. Hold Duration can be written between rebuilds, so
	// RequiresHold is part of the test: a button whose hold has been turned off releases its instance here.
	if (ProgressMaterialInstance && ProgressMaterialInstance->Parent == ProgressMaterial && RequiresHold())
	{
		return;
	}

	ProgressMaterialInstance = (ProgressMaterial && RequiresHold()) ? UMaterialInstanceDynamic::Create(ProgressMaterial, this) : nullptr;
	HoldProgressBrush.SetResourceObject(ProgressMaterialInstance);

	// A brush carries a size of its own, which an image would ask the overlay for and so set a floor under the
	// button. This one only decorates whatever the button already is.
	HoldProgressBrush.SetImageSize(FVector2f::ZeroVector);

	// Painted at rest as well as during a hold, so the parameter starts where a finished hold leaves it rather than
	// at whatever the material happens to default to.
	if (ProgressMaterialInstance && !ProgressParameterName.IsNone())
	{
		ProgressMaterialInstance->SetScalarParameterValue(ProgressParameterName, 0.f);
	}
}

void UUIFrameworkButtonWidget::HandleButtonClicked()
{
	const bool bActiveTriggeringInputAction = IsTriggeringInputActionActive();

	if (!CVarUIFrameworkButtonInputActionTouchBehavior.GetValueOnGameThread() || !bActiveTriggeringInputAction
		|| RequiresHold())
	{
		// No active IA to fire HandleEnhancedInputTriggered for us; broadcast here. A holding button broadcasts
		// here too, because that handler is suppressed for it: the action arriving starts a hold instead.
		OnTriggered.Broadcast();
	}

	if (!CVarUIFrameworkButtonInputActionTouchBehavior.GetValueOnGameThread() || bActiveTriggeringInputAction)
	{
		// IA-bound path: inject the action. HandleEnhancedInputTriggered will broadcast OnTriggered when the IA fires.
		// Never for a holding button. The player pressing the key fires the action's own events already, and this
		// button is in no position to suppress that, so injecting on completion would add a second firing rather than
		// move the first to the end of the hold. The injected value also arrives as a press and would start a fresh
		// hold, on a later input tick that no guard here covers. Anything that has to wait for a hold listens to the
		// button rather than to the action.
		if (!RequiresHold())
		{
			ExecuteTriggeredInput();
		}
	}
}

void UUIFrameworkButtonWidget::HandleUIActionBindingFired()
{
	if (!CanTriggerInputAction())
	{
		return;
	}

	// A holding button is activated by the action's own trigger, which reports through enhanced input. This fires on
	// the key edge with no hold behind it, so acting on it would either activate the button at once or inject the
	// action and open a hold that nobody is holding.
	if (RequiresHold())
	{
		return;
	}

	if (!CVarUIFrameworkButtonInputActionTouchBehavior.GetValueOnGameThread())
	{
		OnTriggered.Broadcast();
	}

	ExecuteTriggeredInput();	
}

void UUIFrameworkButtonWidget::ExecuteTriggeredInput()
{
	// Fire all the bound input action events
	if (TriggeringInputAction)
	{
		if (APlayerController* PlayerController = GetOwningPlayer())
		{
			if (ULocalPlayer* LocalPlayer = PlayerController->GetLocalPlayer())
			{
				if (UEnhancedInputLocalPlayerSubsystem* EnhancedInputLocalPlayerSubsystem = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
				{
					if (const UEnhancedPlayerInput* const PlayerInput = EnhancedInputLocalPlayerSubsystem->GetPlayerInput())
					{
						check(CanTriggerInputAction());
						// Confirm that this input action is active before injecting it
						if (PlayerInput->FindActionInstanceData(TriggeringInputAction.Get()))
						{
							UE_LOGF(LogUIFramework, Verbose, "UUIFrameworkButtonWidget: ExecuteTriggeredInput '%ls' Injected '%ls'", *GetName(), *TriggeringInputAction->GetName());
							FInputActionValue RawValue = FInputActionValue(true);

							// An action value rather than a key, so the action router bindings never see this. The
							// enhanced input bindings do, and get the same events the action's triggers give a real
							// press, so this reaches HandleEnhancedInputStarted exactly as the key would.
							CommonUI::InjectEnhancedInputForAction(LocalPlayer, TriggeringInputAction.Get(), RawValue);
						}
						else
						{
							UE_LOGF(LogUIFramework, Verbose, "UUIFrameworkButtonWidget: ExecuteTriggeredInput '%ls' No ActionData", *GetName());
						}
					}
				}
			}
		}
	}
}

void UUIFrameworkButtonWidget::BindTriggeringInputActionToClick()
{
	if (!TriggeringInputAction)
	{
		return;
	}

	if (!TriggeringBindingHandle.IsValid())
	{
		if (APlayerController* PlayerController = GetOwningPlayer())
		{
			TSharedPtr<SWidget> CurWidget = GetCachedWidget();
			ULocalPlayer* LocalPlayer = PlayerController->GetLocalPlayer();

			if (!LocalPlayer || !CurWidget)
			{
				return;
			}

			// Register a UI Action Binding for the input action so that it can be triggered in Menu mode
			if (const UCommonActivatableWidget* ActivatableWidget = UCommonUIActionRouterBase::FindOwningActivatable(CurWidget, LocalPlayer))
			{
				if (UCommonUIActionRouterBase* ActionRouter = UCommonUIActionRouterBase::Get(*ActivatableWidget))
				{
					FBindUIActionArgs BindArgs(TriggeringInputAction.Get(), false, FSimpleDelegate::CreateUObject(this, &UUIFrameworkButtonWidget::HandleUIActionBindingFired));
					BindArgs.bConsumeInput = TriggeringInputAction->bConsumeInput;
					BindArgs.PriorityWithinCollection = 1;

					// This is a bit of a hack to enforce Pressed trigger if it is the only trigger in an input action.
					// We need this to be able to consume and block other actions
					const bool bHasPressedTrigger = TriggeringInputAction->Triggers.ContainsByPredicate(
						[](const UInputTrigger* Trigger)
						{
							return Cast<UInputTriggerPressed>(Trigger) != nullptr;
						}
					);
					bool ShouldConsumePressed = TriggeringInputAction->bConsumesActionAndAxisMappings && bHasPressedTrigger && TriggeringInputAction->Triggers.Num() == 1;

					BindArgs.KeyEvent = GetClickMethod() == EButtonClickMethod::MouseDown || ShouldConsumePressed ? IE_Pressed : IE_Released;

					TriggeringBindingHandle = ActionRouter->RegisterUIActionBinding(*this, BindArgs);
				}
			}
		}
	}

	// Also bound with the cvar off for a holding button: the action's own trigger reports here and nowhere else.
	if ((CVarUIFrameworkButtonInputActionTouchBehavior.GetValueOnGameThread() || RequiresHold()) && EnhancedInputBindingHandle == 0)
	{
		if (APlayerController* PlayerController = GetOwningPlayer())
		{
			if (UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerController->InputComponent))
			{
				const FEnhancedInputActionEventBinding& Binding = EnhancedInputComponent->BindAction(
					TriggeringInputAction.Get(),
					ETriggerEvent::Triggered,
					this,
					&UUIFrameworkButtonWidget::HandleEnhancedInputTriggered);
				EnhancedInputBindingHandle = Binding.GetHandle();

				// Paired with the above: one activation per press needs to know when the press ended.
				EnhancedInputCompletedBindingHandle = EnhancedInputComponent->BindAction(
					TriggeringInputAction.Get(),
					ETriggerEvent::Completed,
					this,
					&UUIFrameworkButtonWidget::HandleEnhancedInputCompleted).GetHandle();
			}
		}
	}

	// Started opens the progress display and Canceled closes it again, leaving Triggered above as the activation.
	if (RequiresHold() && EnhancedInputStartedBindingHandle == 0)
	{
		if (APlayerController* PlayerController = GetOwningPlayer())
		{
			if (UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerController->InputComponent))
			{
				EnhancedInputStartedBindingHandle = EnhancedInputComponent->BindAction(
					TriggeringInputAction.Get(),
					ETriggerEvent::Started,
					this,
					&UUIFrameworkButtonWidget::HandleEnhancedInputStarted).GetHandle();

				EnhancedInputCanceledBindingHandle = EnhancedInputComponent->BindAction(
					TriggeringInputAction.Get(),
					ETriggerEvent::Canceled,
					this,
					&UUIFrameworkButtonWidget::HandleEnhancedInputCanceled).GetHandle();
			}
		}
	}
}

float UUIFrameworkButtonWidget::GetEffectiveHoldDuration() const
{
	// A button with a triggering action holds on that action's terms and nothing else: an action carrying no
	// hold trigger reports zero, which is what stops such a button holding on the pointer while its key
	// activates at once. Hold Duration answers only for a button with no action of its own.
	return TriggeringInputAction ? GetTriggeringInputActionHoldTime() : HoldDuration;
}

float UUIFrameworkButtonWidget::GetTriggeringInputActionHoldTime() const
{
	if (!TriggeringInputAction)
	{
		return 0.f;
	}

	for (const UInputTrigger* Trigger : TriggeringInputAction->Triggers)
	{
		if (const UInputTriggerHold* HoldTrigger = Cast<UInputTriggerHold>(Trigger))
		{
			return HoldTrigger->HoldTimeThreshold;
		}
	}

	return 0.f;
}

APlayerController* UUIFrameworkButtonWidget::GetOwningPlayer() const
{
	if (APlayerController* PlayerController = Super::GetOwningPlayer())
	{
		return PlayerController;
	}
	else if (UUIFrameworkWidget* FrameworkWidget = Cast<UUIFrameworkWidget>(GetOuter()))
	{
		return FrameworkWidget->GetPlayerController();
	}

	return nullptr;
}

void UUIFrameworkButtonWidget::UnbindTriggeringInputActionToClick()
{
	// A hold running on this action is ended here rather than left to the poll, which would read whichever action
	// replaces it.
	CancelHold();

	if (TriggeringBindingHandle.IsValid())
	{
		TriggeringBindingHandle.Unregister();
	}

	bActionActivatedThisPress = false;

	if (EnhancedInputBindingHandle != 0 || EnhancedInputStartedBindingHandle != 0 || EnhancedInputCanceledBindingHandle != 0
		|| EnhancedInputCompletedBindingHandle != 0)
	{
		if (APlayerController* PlayerController = GetOwningPlayer())
		{
			if (UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerController->InputComponent))
			{
				if (EnhancedInputBindingHandle != 0)
				{
					EnhancedInputComponent->RemoveBindingByHandle(EnhancedInputBindingHandle);
				}

				if (EnhancedInputStartedBindingHandle != 0)
				{
					EnhancedInputComponent->RemoveBindingByHandle(EnhancedInputStartedBindingHandle);
				}

				if (EnhancedInputCanceledBindingHandle != 0)
				{
					EnhancedInputComponent->RemoveBindingByHandle(EnhancedInputCanceledBindingHandle);
				}

				if (EnhancedInputCompletedBindingHandle != 0)
				{
					EnhancedInputComponent->RemoveBindingByHandle(EnhancedInputCompletedBindingHandle);
				}
			}
		}
		EnhancedInputBindingHandle = 0;
		EnhancedInputStartedBindingHandle = 0;
		EnhancedInputCanceledBindingHandle = 0;
		EnhancedInputCompletedBindingHandle = 0;
	}
}

void UUIFrameworkButtonWidget::SetTriggeringEnhancedInputAction(UInputAction* InInputAction)
{
	if (TriggeringInputAction != InInputAction)
	{
		const bool bRequiredHold = RequiresHold();

		UnbindTriggeringInputActionToClick();

		TriggeringInputAction = InInputAction;

		// The action decides whether the button holds, so changing it can start or stop that, and only a
		// button that holds has a progress material to draw.
		if (RequiresHold() != bRequiredHold)
		{
			CancelHold();
			EnsureProgressMaterial();
			UpdateHoldProgressVisibility();
		}

		if (!IsDesignTime())
		{
			BindTriggeringInputActionToClick();

			if (CVarUIFrameworkButtonInputActionTouchBehavior.GetValueOnGameThread())
			{
				// Touch preprocessor is gated on TriggeringInputAction != null. Sync registration
				// when the action toggles between null and non-null at runtime.
				if (TriggeringInputAction && !TouchInputPreProcessor && MyButton.IsValid())
				{
					TouchInputPreProcessor = MakeShared<FUIFTouchInputPreProcessor>();
					TouchInputPreProcessor->SetTargetWidget(MyButton.ToWeakPtr());
					TouchInputPreProcessor->SetOwningWidget(this);
					TouchInputPreProcessor->OnTrackedTouchEnded().BindUObject(this, &UUIFrameworkButtonWidget::HandleTouch);
					TouchInputPreProcessor->OnTrackedTouchClaimChanged().BindUObject(this, &UUIFrameworkButtonWidget::HandleTouchClaimChanged);
					TouchInputPreProcessor->StartTrackingTouch();
				}
				else if (!TriggeringInputAction && TouchInputPreProcessor)
				{
					TouchInputPreProcessor->StopTrackingTouch();
					TouchInputPreProcessor->OnTrackedTouchEnded().Unbind();
					TouchInputPreProcessor->OnTrackedTouchClaimChanged().Unbind();
					TouchInputPreProcessor.Reset();
				}
			}
		}
	}
}

FReply UUIFrameworkButtonWidget::SlateHandleTouchLongPress(const FPointerEvent& PointerEvent)
{
	if (!UIFButton)
	{
		return FReply::Unhandled();
	}
	
	if (CVarUIFrameworkButtonInputActionTouchBehavior.GetValueOnGameThread())
	{
		APlayerController* PlayerController = GetOwningPlayer();
		ULocalPlayer* LocalPlayer = PlayerController ? PlayerController->GetLocalPlayer() : nullptr;
		TSharedPtr<SWidget> CurWidget = GetCachedWidget();

		if (!LocalPlayer || !CurWidget)
		{
			return FReply::Unhandled();
		}

		const UCommonActivatableWidget* OwningActivatable = UCommonUIActionRouterBase::FindOwningActivatable(CurWidget, LocalPlayer);
		if (!OwningActivatable)
		{
			return FReply::Unhandled();
		}

		UCommonUIActionRouterBase* ActionRouter = UCommonUIActionRouterBase::Get(*OwningActivatable);
		if (!ActionRouter || ActionRouter->GetActiveInputMode() != ECommonInputMode::Menu)
		{
			return FReply::Unhandled();
		}
	}

	bLongPressActive = true;
	OnTouchLongPress.ExecuteIfBound();
	return FReply::Handled();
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
	// Reached from the long press preprocessor as well as from the widget, and the preprocessor consumes the touch
	// up once a long press has fired, which is the release a touch hold would otherwise never be told about. A hold
	// the triggering action began is left alone, since no touch started it.
	if (!bHoldFromAction)
	{
		CancelHold();
	}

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
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().RegisterInputPreProcessor(AsShared());
	}
}

void FUIFInputPreProcessor::StopTrackingTouch()
{
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(AsShared());
	}
	TrackedTouchIndex = INDEX_NONE;
}

bool UUIFrameworkButtonWidget::HandleTouch()
{
	UE_LOGF(LogUIFramework, Verbose, "UUIFrameworkButtonWidget: HandleTouch '%ls' HasIA=%d IAActive=%d", *GetName(), TriggeringInputAction != nullptr, IsTriggeringInputActionActive());
	if (!TriggeringInputAction || !IsTriggeringInputActionActive() || !CanTriggerInputAction())
	{
		return false;
	}

	if (RequiresHold())
	{
		// Reached from the touch preprocessor before slate routes the release, and returning true consumes it, so a
		// hold the button's own press began would otherwise run on with the finger already lifted. One the action is
		// running is left alone, since no touch started it.
		if (!bHoldFromAction)
		{
			CancelHold();
		}

		return true;
	}

	HandleButtonClicked();
	return true;
}

void UUIFrameworkButtonWidget::HandleTouchClaimChanged(int32 PointerIndex, bool bClaimed)
{
	if (bClaimed)
	{
		// Nothing is going to press the button for this touch, so the claim stands in for the press. A second finger
		// is refused here and leaves HoldTouchPointerIndex on the touch that is running.
		if (BeginHold(false))
		{
			HoldTouchPointerIndex = PointerIndex;
			ReportHoldPressed();
		}

		return;
	}

	if (PointerIndex == HoldTouchPointerIndex)
	{
		CancelHold();
	}
}

bool UUIFrameworkButtonWidget::IsTriggeringInputActionActive() const
{
	if (!TriggeringInputAction)
	{
		return false;
	}

	APlayerController* PlayerController = GetOwningPlayer();
	ULocalPlayer* LocalPlayer = PlayerController ? PlayerController->GetLocalPlayer() : nullptr;
	if (!LocalPlayer)
	{
		return false;
	}

	UEnhancedInputLocalPlayerSubsystem* EnhancedInputSubsystem = LocalPlayer->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
	const UEnhancedPlayerInput* PlayerInput = EnhancedInputSubsystem ? EnhancedInputSubsystem->GetPlayerInput() : nullptr;
	if (!PlayerInput)
	{
		return false;
	}

	// Action instance data only exists when the action is mapped to a key by a currently-applied mapping context.
	return PlayerInput->FindActionInstanceData(TriggeringInputAction.Get()) != nullptr;
}

bool UUIFrameworkButtonWidget::CanTriggerInputAction() const
{
	TSharedPtr<SWidget> Widget = GetCachedWidget();
	if (!Widget.IsValid())
	{
		return false;
	}

	for (; Widget.IsValid(); Widget = Widget->GetParentWidget())
	{
		if (!Widget->IsEnabled())
		{
			return false;
		}
	}

	return true;
}

void UUIFrameworkButtonWidget::HandleEnhancedInputTriggered(const FInputActionValue& Value)
{
	if (!Value.IsNonZero())
	{
		// Returning the value to neutral; not a real press
		return;
	}

	if (!CanTriggerInputAction())
	{
		return;
	}

	if (RequiresHold())
	{
		// The action's own trigger decides this, so here it has already waited however long it asks for. Taking the
		// click path reports the activation exactly as a pointer hold does.
		//
		// A trigger that keeps reporting while the key is held, which both a bare action and a hold trigger left at
		// its default do, finds no display hold running on the second report and activates nothing. A hold that
		// HoldDuration is timing finishes on its own.
		if (HoldTickerHandle.IsValid() && bHoldDisplayOnly)
		{
			StopHold();
			SlateHandleClicked();
		}

		return;
	}

	if (bActionActivatedThisPress)
	{
		return;
	}

	bActionActivatedThisPress = true;
	OnTriggered.Broadcast();
}

void UUIFrameworkButtonWidget::HandleEnhancedInputCompleted()
{
	// The action has stopped reporting, so whatever it reports next belongs to a new press.
	bActionActivatedThisPress = false;
}

void UUIFrameworkButtonWidget::HandleEnhancedInputStarted()
{
	// Nothing presses the button for the action, so this stands in for the press and opens the progress display.
	// Enhanced input times it and reports the end through HandleEnhancedInputTriggered.
	if (BeginHold(true))
	{
		ReportHoldPressed();
	}
}

void UUIFrameworkButtonWidget::HandleEnhancedInputCanceled()
{
	// Let go before the action's hold trigger reached its threshold.
	CancelHold();
}

void UUIFrameworkButtonWidget::ReportHoldPressed()
{
	// Nothing pressed the button for a hold the action or a covered touch began, so the press it stands for is
	// reported here rather than by the base class.
	OnPressed.Broadcast();
}

FUIFTouchInputPreProcessor::FUIFTouchInputPreProcessor()
{
	WidgetClassesToIgnore.Reserve(4);

	WidgetClassesToIgnore.Add(FSoftObjectPath(
		TEXT("/Game/Athena/HUD/Bacchus/FortInWorldInteractionLayer.FortInWorldInteractionLayer_C")));
	WidgetClassesToIgnore.Add(FSoftObjectPath(
		TEXT("/Game/Athena/HUD/Bacchus/BacchusInteractionLayer.BacchusInteractionLayer_C")));
	WidgetClassesToIgnore.Add(FSoftObjectPath(
		TEXT("/FortniteCoreUI/HUD/Bacchus/AthenaTouchControlRegion.AthenaTouchControlRegion_C")));
	WidgetClassesToIgnore.Add(FSoftObjectPath(
		TEXT("/Game/Athena/HUD/Bacchus/WBP_TouchMoveStickCanvas.WBP_TouchMoveStickCanvas_C")));
}

FUIFTouchInputPreProcessor::~FUIFTouchInputPreProcessor()
{
	ReleaseAllTouchClaims();
}

void FUIFTouchInputPreProcessor::Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor)
{
	if (TouchClaimedPointerIndices.IsEmpty())
	{
		return;
	}

	// Safety net: Don't keep a claim if Slate doesn't have it
	const UWidget* Owner = OwningWidget.Get();
	const APlayerController* PlayerController = Owner ? Owner->GetOwningPlayer() : nullptr;
	const ULocalPlayer* LocalPlayer = PlayerController ? PlayerController->GetLocalPlayer() : nullptr;
	TSharedPtr<const FSlateUser> SlateUser = LocalPlayer ? LocalPlayer->GetSlateUser() : nullptr;

	// Releasing a claim can run blueprint through the button's hold interrupted event, and that can tear the button
	// down and empty TouchClaimedPointerIndices, so the stale claims are all removed before any of them is released.
	TArray<int32, TInlineAllocator<4>> StalePointerIndices;
	for (int32 Index = TouchClaimedPointerIndices.Num() - 1; Index >= 0; --Index)
	{
		const int32 PointerIndex = TouchClaimedPointerIndices[Index];

		// Considered stale unless we can confirm it still present in Slate
		bool bStale = true;
		if (SlateUser.IsValid())
		{
			const FVector2f PointerPosition = SlateUser->GetPointerPosition(PointerIndex);
			bStale = PointerPosition == FVector2f::ZeroVector;
		}

		if (bStale)
		{
			StalePointerIndices.Add(PointerIndex);
			TouchClaimedPointerIndices.RemoveAt(Index);
		}
	}

	for (int32 PointerIndex : StalePointerIndices)
	{
		SetTouchClaim(PointerIndex, false);
	}
}

static bool IsWidgetHitTestVisible(const TSharedPtr<SWidget>& InWidget)
{
	if (!InWidget.IsValid() || !InWidget->GetVisibility().IsHitTestVisible())
	{
		return false;
	}
	for (TSharedPtr<SWidget> Parent = InWidget->GetParentWidget(); Parent.IsValid(); Parent = Parent->GetParentWidget())
	{
		if (!Parent->GetVisibility().AreChildrenHitTestVisible())
		{
			return false;
		}
	}
	return true;
}

bool FUIFTouchInputPreProcessor::HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent)
{
	// Observe-only: never consumes the event and never mutates the hit-test grid
	if (!CVarUIFrameworkButtonInputActionTouchBehavior.GetValueOnGameThread() || !MouseEvent.IsTouchEvent())
	{
		return false;
	}

	const TSharedPtr<SWidget> PinnedTargetWidget = TargetWidget.Pin();
	if (!PinnedTargetWidget.IsValid())
	{
		return false;
	}

	const int32 PointerIndex = MouseEvent.GetPointerIndex();
	const UWidget* OwnerWidget = OwningWidget.Get();
	const FGeometry& TargetGeometry = PinnedTargetWidget->GetTickSpaceGeometry();
	const FVector2f TouchPosition = MouseEvent.GetScreenSpacePosition();
	const bool bUnderTarget = TargetGeometry.IsUnderLocation(TouchPosition);

	UE_LOGF(LogUIFramework, Verbose, "FUIFTouchInputPreProcessor: HandleMouseButtonDownEvent '%ls' Ptr=%d UnderTarget=%d TouchLocal=(%.0f,%.0f) Size=(%.0f,%.0f) Scale=%.2f",
		OwnerWidget ? *OwnerWidget->GetName() : TEXT("none"), PointerIndex, bUnderTarget,
		TargetGeometry.AbsoluteToLocal(TouchPosition).X, TargetGeometry.AbsoluteToLocal(TouchPosition).Y,
		TargetGeometry.GetLocalSize().X, TargetGeometry.GetLocalSize().Y, TargetGeometry.Scale);

	if (!TouchClaimedPointerIndices.Contains(PointerIndex) && bUnderTarget)
	{
		const UUIFrameworkButtonWidget* OwningButton = Cast<UUIFrameworkButtonWidget>(OwnerWidget);
		const bool bInputActionActive = !OwningButton || OwningButton->IsTriggeringInputActionActive();
		const bool bHitTestReachable = IsWidgetHitTestVisible(PinnedTargetWidget);
		if (bHitTestReachable && bInputActionActive)
		{
			TouchClaimedPointerIndices.Add(PointerIndex);
			SetTouchClaim(PointerIndex, true);

			// Slate routes this touch to the target a moment later when nothing is above it, and the press it makes
			// runs the hold. Only a touch that a touch control layer takes instead needs this claim to stand in for one.
			if (IsTouchTakenByIgnoredLayer(SlateApp, MouseEvent))
			{
				OnTrackedTouchClaimChangedDelegate.ExecuteIfBound(PointerIndex, true);
			}
		}
		else
		{
			UE_LOGF(LogUIFramework, Verbose, "FUIFTouchInputPreProcessor: HandleMouseButtonDownEvent '%ls' Declined Reachable=%d IAActive=%d", OwnerWidget ? *OwnerWidget->GetName() : TEXT("none"), bHitTestReachable, bInputActionActive);
		}
	}

	return false;
}

bool FUIFTouchInputPreProcessor::HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent)
{
	const int32 PointerIndex = MouseEvent.GetPointerIndex();
	if (TouchClaimedPointerIndices.Remove(PointerIndex) > 0)
	{
		SetTouchClaim(PointerIndex, false);
	}

	if (!TargetWidget.IsValid())
	{
		return false;
	}

	if (MouseEvent.IsTouchEvent() && IsInputHittingWidget(SlateApp, MouseEvent) && OnTrackedTouchEndedDelegate.IsBound())
	{
		return OnTrackedTouchEndedDelegate.Execute();
	}

	return false;
}

void FUIFTouchInputPreProcessor::SetTargetWidget(TWeakPtr<SWidget> InWidget)
{
	TargetWidget = InWidget;
}

void FUIFTouchInputPreProcessor::SetOwningWidget(const UWidget* InWidget)
{
	OwningWidget = InWidget;
}

void FUIFTouchInputPreProcessor::StartTrackingTouch()
{
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().RegisterInputPreProcessor(AsShared());
	}
}

void FUIFTouchInputPreProcessor::StopTrackingTouch()
{
	// Make sure we aren't keeping a hold on pointer index
	ReleaseAllTouchClaims();

	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(AsShared());
	}
}

void FUIFTouchInputPreProcessor::SetTouchClaim(int32 PointerIndex, bool bClaimed) const
{
	UE_LOGF(LogUIFramework, Verbose, "FUIFTouchInputPreProcessor: SetTouchClaim broadcast PointerIndex=%d Claimed=%d", PointerIndex, bClaimed);
	FUIFrameworkModule::OnTouchClaimChanged().Broadcast(PointerIndex, bClaimed);

	// Claims are reported from the down handler, the only place that knows whether the target is getting the touch
	// anyway. Releases come from here, so that none of the three things that end one is missed.
	if (!bClaimed)
	{
		OnTrackedTouchClaimChangedDelegate.ExecuteIfBound(PointerIndex, false);
	}
}

void FUIFTouchInputPreProcessor::ReleaseAllTouchClaims()
{
	if (TouchClaimedPointerIndices.IsEmpty())
	{
		return;
	}

	// Emptied before releasing, for the same reason as in Tick.
	const TArray<int32> ReleasedPointerIndices = MoveTemp(TouchClaimedPointerIndices);
	TouchClaimedPointerIndices.Reset();

	for (int32 PointerIndex : ReleasedPointerIndices)
	{
		SetTouchClaim(PointerIndex, false);
	}
}

bool FUIFTouchInputPreProcessor::IsTouchTakenByIgnoredLayer(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) const
{
	const TSharedPtr<SWidget> PinnedTargetWidget = TargetWidget.Pin();
	if (!PinnedTargetWidget.IsValid())
	{
		return false;
	}

	// The path Slate itself will route this event down. For touch it reaches the bacchus interaction layers, which
	// sit above the HUD, so a button under one is absent from it.
	const FWidgetPath TopWidgetPath =
		SlateApp.LocateWindowUnderMouse(MouseEvent.GetScreenSpacePosition(), SlateApp.GetInteractiveTopLevelWindows());

	if (TopWidgetPath.ContainsWidget(PinnedTargetWidget.Get()))
	{
		return false;
	}

	// Only the path Slate is about to use is read here, because looking beneath it means taking widgets out of the
	// hit test grid, which would hand this touch to the button instead of the layer. A widget sitting between the
	// layer and the button is therefore not seen.
	for (int32 Index = 0; Index < TopWidgetPath.Widgets.Num(); ++Index)
	{
		if (IsIgnoredLayer(TopWidgetPath.Widgets[Index].Widget))
		{
			return true;
		}
	}

	return false;
}

bool FUIFTouchInputPreProcessor::IsIgnoredLayer(const TSharedRef<SWidget>& Widget) const
{
	if (Widget->GetWidgetClass().GetWidgetType() != SObjectWidget::StaticWidgetClass().GetWidgetType())
	{
		return false;
	}

	const UUserWidget* UMGWidget = StaticCastSharedRef<SObjectWidget>(Widget)->GetWidgetObject();
	return IsValid(UMGWidget) && WidgetClassesToIgnore.Contains(FSoftObjectPath(UMGWidget->GetClass()));
}

bool FUIFTouchInputPreProcessor::IsInputHittingWidget(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent)
{
	TSharedPtr<SWidget> PinnedTargetWidget = TargetWidget.Pin();
	if (!PinnedTargetWidget.IsValid())
		return false;

	const FGeometry& ButtonGeometry = PinnedTargetWidget->GetTickSpaceGeometry();
	const FVector2f TouchPosition = MouseEvent.GetScreenSpacePosition();

	// Do not even start the search if we don't click inside the widget
	if (!ButtonGeometry.IsUnderLocation(TouchPosition))
	{
		UE_LOGF(LogUIFramework, Verbose, "FUIFTouchInputPreProcessor: IsInputHittingWidget UnderTarget=0 Result=0");
		return false;
	}

	// Get the path to the top interactable widget
	// In the case of touch this will go to the bacchus interaction layers
	FWidgetPath TopWidgetPath =
		SlateApp.LocateWindowUnderMouse(TouchPosition, SlateApp.GetInteractiveTopLevelWindows());

	// There is nothing on top so we do not need to do all the other stuff
	if (TopWidgetPath.ContainsWidget(PinnedTargetWidget.Get()))
	{
		UE_LOGF(LogUIFramework, Verbose, "FUIFTouchInputPreProcessor: IsInputHittingWidget UnderTarget=1 ButtonInTopPath=1 Result=1");
		return true;
	}

	// Get HittestGrid to do our custom test ignoring the bacchus layers
	FHittestGrid& Grid = TopWidgetPath.GetWindow()->GetHittestGrid();

	// Helper function to remove since WidgetClassesToIgnore could have hittable children (SImage, STutorialHighlight, etc)
	TFunction<void(SWidget*)> RemoveFromHittestGrid = [&Grid, &RemoveFromHittestGrid](SWidget* InWidget)
	{
		if (!InWidget)
		{
			return;
		}
		Grid.RemoveWidget(InWidget);
		FChildren* Children = InWidget->GetAllChildren();
		if (Children)
		{
			const int32 NumChildren = Children->Num();
			for (int32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
			{
				RemoveFromHittestGrid(&Children->GetChildAt(ChildIndex).Get());
			}
		}
	};

	TArray<TWeakPtr<SWidget>> AllRemovedRoots;
	bool bButtonHit = false;
	SWidget* NextIgnoredHit = nullptr;
	do
	{
		// Calculate the HitPath without the interaction layers
		TArray<FWidgetAndPointer> HitPath = Grid.GetBubblePath(TouchPosition, 0.0f, false);

		// Try to find the Widget in this path, if it is in this path then a child (or the widget itself) got the input
		bButtonHit = Algo::FindLastByPredicate(HitPath, [&](const FWidgetAndPointer& Entry) { return Entry.Widget == PinnedTargetWidget; }) != nullptr;
		if (bButtonHit)
		{
			break;
		}

		// Find the leaf-most SObjectWidget whose UMG class is in the ignore list.
		NextIgnoredHit = nullptr;
		FWidgetAndPointer* Found = Algo::FindLastByPredicate(HitPath, [this](const FWidgetAndPointer& Entry)
			{
				return IsIgnoredLayer(Entry.Widget);
			});
		if (Found)
		{
			NextIgnoredHit = &Found->Widget.Get();
		}

		if (NextIgnoredHit)
		{
			RemoveFromHittestGrid(NextIgnoredHit);
			AllRemovedRoots.Add(NextIgnoredHit->AsShared().ToWeakPtr());
		}
	}
	while (NextIgnoredHit);

	for (TWeakPtr<SWidget>& Widget : AllRemovedRoots)
	{
		if (TSharedPtr<SWidget> WidgetPtr = Widget.Pin())
		{
			WidgetPtr->Invalidate(EInvalidateWidgetReason::Paint);
		}
	}

	UE_LOGF(LogUIFramework, Verbose, "FUIFTouchInputPreProcessor: IsInputHittingWidget UnderTarget=1 ButtonInTopPath=0 OccludersRemoved=%d Result=%d", AllRemovedRoots.Num(), bButtonHit);
	return bButtonHit;
}