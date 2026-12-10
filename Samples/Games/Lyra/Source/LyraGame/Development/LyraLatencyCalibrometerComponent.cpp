// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LyraLatencyCalibrometerComponent.h"

#include "Blueprint/UserWidget.h"
#include "Components/InputComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "LyraLatencyCalibrometerWidget.h"
#include "LyraLogChannels.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LyraLatencyCalibrometerComponent)

ULyraLatencyCalibrometerComponent::ULyraLatencyCalibrometerComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = false;
}

void ULyraLatencyCalibrometerComponent::BeginPlay()
{
	Super::BeginPlay();

	if (IConsoleVariable* EnabledCVar = IConsoleManager::Get().FindConsoleVariable(LyraLatencyCalibrometer::EnabledCVarName))
	{
		CalibrometerCVarChangedHandle = EnabledCVar->OnChangedDelegate().AddUObject(this, &ULyraLatencyCalibrometerComponent::OnCalibrometerCVarChanged);
	}

	// The controller's input component usually isn't ready yet at BeginPlay (it's created during InitInputSystem,
	// after ReceivedPlayer); ReceivedPlayer drives the first bind. Try here too in case the CVar is already set.
	BindCalibrometerInput();
	UpdateCalibrometerWidget();
}

void ULyraLatencyCalibrometerComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (CalibrometerCVarChangedHandle.IsValid())
	{
		if (IConsoleVariable* EnabledCVar = IConsoleManager::Get().FindConsoleVariable(LyraLatencyCalibrometer::EnabledCVarName))
		{
			EnabledCVar->OnChangedDelegate().Remove(CalibrometerCVarChangedHandle);
		}
		CalibrometerCVarChangedHandle.Reset();
	}

	if (CalibrometerWidget)
	{
		CalibrometerWidget->RemoveFromParent();
		CalibrometerWidget = nullptr;
	}

	Super::EndPlay(EndPlayReason);
}

void ULyraLatencyCalibrometerComponent::ReceivedPlayer()
{
	Super::ReceivedPlayer();

	// The owning player controller's input component is created in InitInputSystem, immediately before
	// ReceivedPlayer fires, so this is the first reliable point at which the test key can be bound.
	BindCalibrometerInput();
	UpdateCalibrometerWidget();
}

void ULyraLatencyCalibrometerComponent::BindCalibrometerInput()
{
	if (bInputBound)
	{
		return;
	}

	APlayerController* PC = GetController<APlayerController>();
	if (PC == nullptr || !PC->IsLocalController() || PC->InputComponent == nullptr)
	{
		return;
	}

	// A raw key bind (not an Enhanced Input action) keeps the latency measurement off the gameplay input
	// pipeline. Bound on the player controller's own input component so the binding lives and dies with it.
	const FKey TestKey = LyraLatencyCalibrometer::GetTestKey();
	PC->InputComponent->BindKey(TestKey, IE_Pressed, this, &ULyraLatencyCalibrometerComponent::OnCalibrometerInputPressed).bConsumeInput = false;
	PC->InputComponent->BindKey(TestKey, IE_Released, this, &ULyraLatencyCalibrometerComponent::OnCalibrometerInputReleased).bConsumeInput = false;
	bInputBound = true;
}

void ULyraLatencyCalibrometerComponent::OnCalibrometerCVarChanged(IConsoleVariable* Variable)
{
	UpdateCalibrometerWidget();
}

void ULyraLatencyCalibrometerComponent::UpdateCalibrometerWidget()
{
	APlayerController* PC = GetController<APlayerController>();
	const bool bShouldShow = LyraLatencyCalibrometer::IsEnabled() && PC != nullptr && PC->IsLocalController();

	if (bShouldShow && !CalibrometerWidget)
	{
		CalibrometerWidget = CreateWidget<ULyraLatencyCalibrometerWidget>(PC);
		if (CalibrometerWidget)
		{
			// Drawn above the game HUD so the calibration square is always visible.
			constexpr int32 CalibrometerZOrder = 1000;
			CalibrometerWidget->AddToViewport(CalibrometerZOrder);
			CalibrometerWidget->SetActive(false);
		}
		else
		{
			UE_LOGF(LogLyra, Error, "Failed to create calibrometer widget for controller %ls", *GetNameSafe(PC));
		}
	}
	else if (!bShouldShow && CalibrometerWidget)
	{
		CalibrometerWidget->RemoveFromParent();
		CalibrometerWidget = nullptr;
	}
}

void ULyraLatencyCalibrometerComponent::OnCalibrometerInputPressed()
{
	if (CalibrometerWidget)
	{
		CalibrometerWidget->SetActive(true);
	}
}

void ULyraLatencyCalibrometerComponent::OnCalibrometerInputReleased()
{
	if (CalibrometerWidget)
	{
		CalibrometerWidget->SetActive(false);
	}
}
